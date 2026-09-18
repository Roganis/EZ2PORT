#!/usr/bin/env python3
"""clipedit - the visual clip editor (MODDING.md 2.7): a local page over the
JSON form, previewed through the port's own renderer.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    python3 tools/clipedit.py --root "/path/to/Final EX" --theme ~/.config/ez2port/themes/mine \\
                              "system\\title\\Common\\InsertCoin.str" [--port 8765]
    python3 tools/clipedit.py --root ... --theme ... "bg\\Complex\\Complex.scr"     # a SCENE
    python3 tools/clipedit.py --root ... --theme ...                              # a PICKER page
    ./clipedit.sh [--install]      the one-click launcher (root and theme from
                                   ~/.config/ez2port.conf; --install writes the
                                   desktop entry)

Opens http://127.0.0.1:8765/ - a timeline with the layers as rows and the
keyframes as markers (drag one along the timeline to move it, click to edit
every field of it, shift-click a row to add one), the layer's texture list
with a picker over the clip's folder, and a LIVE preview rendered by one
persistent `ez2bga --serve` (the same combiner recipes the game uses, so
what the author sees is what the port draws) - tens of milliseconds a
frame, so the frame slider scrubs, Play plays, and the sprites are DRAGGED
ON THE PICTURE: every layer's drawn quad is a hit box (asked of the
renderer, so it sits exactly where the port draws), drag moves the key
that is active at the frame (shift: every key of the layer), the corner
handles scale it about its centre, the wheel rotates it. A picture
dropped on the preview (PNG, BMP...) is written as an .abm beside the
theme's clip and added to the selected layer, with a key at the frame
when the layer had none. Save writes `<theme>/<game path>.str.json`, which
a running `ez2play --theme <theme>` (with F12's inspector) reloads in place
within half a second; Export writes the binary `.str` beside it.

A `.scr` SCENE opens the same page in its scene mode: the ten sections as
rows on a tick axis (a tick is a frame at 60 Hz), the events as markers -
drag, click to edit its tick, type, name and the decoration bytes of a flag
or cloth record, shift-click a row to add a clip record - a picker over the
scene folder's clips, and the preview at any second from `ez2bga`. Save
writes `<theme>/<game path>.scr.json`, which the port plays in the scene's
place (its clips stay the game's, beside the original).

THE OTHER PAGES (EDITOR-ROADMAP.md, tools/editor/): the game tree at
/?pick=1 (export / import / reset per texture, zips per node, flipbooks,
movies, sounds), the screen composer at /screen?screen=NAME, the text
plates at /text, the themes at /themes. `tools/editor/selftest.py` drives
them all against the real game on a throwaway theme.

No dependency beyond Python 3 and a browser (Pillow for pictures, the
system ffmpeg for video and non-WAV audio): the page is served by this script, the conversions are
`ez2asset to-json / from-json`, the preview is `ez2bga --serve`. Nothing here reads or writes the game tree - only the
theme's folder and a scratch folder for previews of unsaved edits.
"""
import argparse
import gzip
import io
import http.server
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse
import webbrowser

HERE = os.path.dirname(os.path.abspath(__file__))
PORT_DIR = os.path.abspath(os.path.join(HERE, ".."))


sys.path.insert(0, HERE)
from editor.common import find_tool, resolve_ci  # noqa: E402


def rotate_backups(path, keep=3):
    """Keep the last `keep` versions of a file the editor overwrites, as
    `<path>.bak1` (the previous one) .. `.bak3` (Q2/Q8: a save or an import
    is otherwise unrecoverable - "reset" only goes back to the GAME's
    file). Does nothing when there is nothing to keep."""
    if not os.path.exists(path):
        return
    for i in range(keep, 1, -1):
        older, newer = "%s.bak%d" % (path, i), "%s.bak%d" % (path, i - 1)
        if os.path.exists(newer):
            os.replace(newer, older)
    try:
        shutil.copy2(path, path + ".bak1")
    except OSError:
        pass


class State:
    def __init__(self, a):
        self.root = a.root
        self.theme = os.path.abspath(a.theme)
        self.exe = a.exe
        self.scratch = tempfile.mkdtemp(prefix="clipedit_")
        self.asset = find_tool("ez2asset")
        self.bga = find_tool("ez2bga")
        self.proc = None            # the persistent renderer, started on first use
        self.opened = None          # the doc it holds, as sorted JSON
        self.lock = threading.Lock()
        # O1: the thumbnail renderer is its OWN process, so it must not wait
        # behind the editing renderer - a burst of thumbnails used to stall
        # /preview for a second (EDITOR-ROADMAP.md "Second round")
        self.thumb_lock = threading.Lock()
        self.last_ping = time.time()
        self.times = []             # when each preview was served (the /stats jitter figures)
        self.rel = None             # nothing open: the page is the clip picker
        self.doc = None
        self._clips = None
        self.trace = getattr(a, "trace", None)
        self._tree = None           # the game's structure (tools/gametree.py), built on first ask
        self._tree_dirty = False    # the theme changed: re-badge, do not rebuild (O2)
        self._tree_stamp = None     # the manifests' mtimes when it was built
        self.tree_gen = 0           # bumped on every re-badge or rebuild (the ETag)
        self.thumbproc = None       # a second ez2bga --serve for thumbnails, so editing is never disturbed
        self.composer = None        # the screen composer (tools/editor/screens.py), made on first use
        self.thumb_open = None
        if a.clip:
            err = self.open(a.clip)
            if err:
                sys.exit("clipedit: " + err)

    def open(self, rel):
        """Make `rel` (a game path, .str or .scr, JSON or not) the clip being
        edited. Returns "" or the reason it could not be."""
        rel = rel.replace("\\", "/").strip("/")
        if rel.lower().endswith(".json"):
            rel = rel[:-5]
        is_scene = rel.lower().endswith(".scr")
        game_file = resolve_ci(self.root, rel)
        theme_json = os.path.join(self.theme, *rel.split("/")) + ".json"
        theme_str = os.path.join(self.theme, *rel.split("/"))
        if os.path.exists(theme_json):
            with open(theme_json, encoding="utf-8") as f:
                doc = json.load(f)
        else:
            src = theme_str if os.path.exists(theme_str) else game_file
            if not src:
                return "%s is neither in the theme nor in the game tree" % rel
            out = subprocess.run([self.asset, "to-json", src], capture_output=True, text=True)
            if out.returncode != 0:
                return "ez2asset to-json failed: %s" % out.stderr.strip()
            doc = json.loads(out.stdout)
        self.rel, self.is_scene, self.game_file = rel, is_scene, game_file
        self.theme_json, self.theme_str, self.doc = theme_json, theme_str, doc
        self.opened = None
        return ""

    def manifest_stamp(self):
        """The screens/ manifests' mtimes - what a REBUILD depends on. A
        theme's own files do not: they only change the badges."""
        d = os.path.join(PORT_DIR, "screens")
        out = []
        for base in (d, os.path.join(self.theme, "screens")):
            try:
                for f in sorted(os.listdir(base)):
                    out.append((f, os.path.getmtime(os.path.join(base, f))))
            except OSError:
                pass
        return tuple(out)

    def game_tree(self, refresh=False):
        """The screens / roles / clips / textures tree (tools/gametree.py).
        Built once (a second, 2.2 MB); after a theme write it is RE-BADGED
        in place (milliseconds), and rebuilt only on `refresh` or when a
        manifest changed - which is the only thing that moves the roles."""
        sys.path.insert(0, HERE)
        import gametree
        stamp = self.manifest_stamp()
        if self._tree is None or refresh or stamp != self._tree_stamp:
            self._tree = gametree.Builder(self.root, self.theme).build(self.trace)
            self._tree_stamp = stamp
            self._tree_dirty = False
            self.tree_gen += 1
        elif self._tree_dirty:
            gametree.rebadge(self._tree, gametree.theme_file_set(self.theme))
            self._tree["theme"] = self.theme
            self._tree_dirty = False
            self.tree_gen += 1
        return self._tree

    def thumb_key(self, path, big=False):
        """The cache file a thumbnail of `path` lands in - one place, so an
        invalidation can delete exactly the ones that changed (O2)."""
        return "%s-%s.png" % (path.replace("/", "_").replace("\\", "_"), "big" if big else "s")

    def drop_thumbs(self, paths=None):
        """Forget the thumbnails of `paths` (all of them when None)."""
        cache = os.path.join(self.scratch, "thumbs")
        if not os.path.isdir(cache):
            return 0
        n = 0
        if paths is None:
            for f in os.listdir(cache):
                os.unlink(os.path.join(cache, f))
                n += 1
            return n
        for p in paths:
            for big in (False, True):
                f = os.path.join(cache, self.thumb_key(p, big))
                if os.path.exists(f):
                    os.unlink(f)
                    n += 1
        return n

    def thumb(self, path, big=False):
        """A small PNG of a game path: a clip at a third of its length through
        a second serve renderer, a texture decoded by ez2asset. Cached in the
        scratch folder. None without Pillow."""
        try:
            from PIL import Image
        except ImportError:
            return None
        key = self.thumb_key(path, big)
        cache = os.path.join(self.scratch, "thumbs")
        os.makedirs(cache, exist_ok=True)
        out = os.path.join(cache, key)
        if os.path.exists(out):
            with open(out, "rb") as f:
                return f.read()
        low = path.lower()
        src = resolve_ci(self.theme, path) if self.theme else None
        if src and low.endswith((".str", ".scr")) and not os.path.exists(src):
            src = src + ".json" if os.path.exists(src + ".json") else None
        if not src:
            src = resolve_ci(self.root, path)
        if not src:
            return None
        bmp = os.path.join(cache, "frame.bmp")
        if low.endswith((".str", ".scr")):
            env = dict(os.environ, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy")
            if not self.thumbproc or self.thumbproc.poll() is not None:
                self.thumbproc = subprocess.Popen([self.bga, "--serve", "--root", self.root, "--theme", self.theme],
                                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                                                  text=True, bufsize=1, env=env)
                self.thumb_open = None
                while self.thumbproc.stdout.readline().strip() != "ready":
                    pass
            p = self.thumbproc
            def cmd(l):
                p.stdin.write(l + "\n"); p.stdin.flush(); return p.stdout.readline().strip()
            if self.thumb_open != src:
                ans = cmd(("scene " if low.endswith(".scr") else "open ") + src)
                if not ans.startswith("ok"):
                    return None
                self.thumb_open = src
                self.thumb_frames = int(ans.split()[2]) if ans.startswith("ok clip") else 300
            frame = max(0, self.thumb_frames // 3) if low.endswith(".str") else 120
            if not cmd("frame %d %s" % (frame, bmp)).startswith("ok"):
                return None
            im = Image.open(bmp).convert("RGB")
        else:
            png = os.path.join(cache, "tex.png")
            if subprocess.run([self.asset, "png", "--key-black", src, png], capture_output=True).returncode != 0:
                return None
            im = Image.open(png).convert("RGBA")
            # a keyed sprite on a checker, so a white plate and a black one both read
            bg = Image.new("RGBA", im.size, (40, 40, 40, 255))
            for y in range(0, im.height, 16):
                for x in range(0, im.width, 16):
                    if (x // 16 + y // 16) % 2:
                        bg.paste((64, 64, 64, 255), (x, y, x + 16, y + 16))
            im = Image.alpha_composite(bg, im).convert("RGB")
        im.thumbnail((640, 480) if big else (160, 120))
        im.save(out, "PNG", optimize=False)
        with open(out, "rb") as f:
            return f.read()

    def clips(self):
        """Every clip and scene the picker offers: the theme's own first, then
        the game's system tree, as game paths. Walked once."""
        if self._clips is not None:
            return self._clips
        found = {}
        for base, tag in ((self.theme, "theme"), (os.path.join(self.root, "system"), "game")):
            top = self.theme if tag == "theme" else self.root
            for dp, dn, fn in os.walk(base):
                dn.sort()
                for f in sorted(fn):
                    low = f.lower()
                    if low.endswith((".str", ".scr", ".str.json", ".scr.json")):
                        rel = os.path.relpath(os.path.join(dp, f), top).replace(os.sep, "/")
                        if rel.lower().endswith(".json"):
                            rel = rel[:-5]
                        found.setdefault(rel.lower(), (rel, tag))
        self._clips = sorted(found.values(), key=lambda t: (t[1] != "theme", t[0].lower()))
        return self._clips

    def save(self, doc):
        # the theme gains (or keeps) this clip: re-badge, and only this
        # clip's thumbnail is stale (O2)
        self._tree_dirty = True
        self.drop_thumbs([self.rel])
        os.makedirs(os.path.dirname(self.theme_json), exist_ok=True)
        rotate_backups(self.theme_json)
        with open(self.theme_json, "w", encoding="utf-8") as f:
            json.dump(doc, f, indent=1)
        self.doc = doc
        # prove it parses back, the way the port will read it
        chk = subprocess.run([self.asset, "from-json", self.theme_json,
                              os.path.join(self.scratch, "check.scr" if self.is_scene else "check.str")],
                             capture_output=True, text=True)
        return chk.returncode == 0, (chk.stderr or chk.stdout).strip()

    def export(self):
        out = subprocess.run([self.asset, "from-json", self.theme_json, self.theme_str],
                             capture_output=True, text=True)
        return out.returncode == 0, (out.stderr or out.stdout).strip() or self.theme_str

    # ---- the persistent renderer (ez2bga --serve) ----------------------------

    def _serve(self):
        """One ez2bga for the session: the platform stays up, a frame is a
        command on its stdin. Restarted if it died."""
        if self.proc and self.proc.poll() is None:
            return self.proc
        env = dict(os.environ, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy")
        cmd = [self.bga, "--serve", "--root", self.root, "--theme", self.scratch, "--theme", self.theme]
        self.proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     stderr=subprocess.DEVNULL, text=True, bufsize=1, env=env)
        self.opened = None
        while True:
            line = self.proc.stdout.readline()
            if not line:
                raise RuntimeError("ez2bga --serve did not start")
            if line.strip() == "ready":
                break
        return self.proc

    def _cmd(self, line, until=None):
        """Send one command; the answer line, or every line up to `until`."""
        p = self._serve()
        p.stdin.write(line + "\n")
        p.stdin.flush()
        if until is None:
            return p.stdout.readline().strip()
        out = []
        while True:
            l = p.stdout.readline()
            if not l or l.strip() == until:
                break
            out.append(l.strip())
        return out

    def _ensure(self, doc):
        """The renderer holds the doc as last posted; re-open only on a change.
        The scratch copy sits at the clip's own game path under a scratch
        theme, so its textures resolve as they will in the port."""
        key = json.dumps(doc, sort_keys=True)
        if key == self.opened:
            return ""
        scratch_json = os.path.join(self.scratch, *self.rel.split("/")) + ".json"
        os.makedirs(os.path.dirname(scratch_json), exist_ok=True)
        with open(scratch_json, "w", encoding="utf-8") as f:
            json.dump(doc, f)
        ans = self._cmd(("scene " if self.is_scene else "open ") + scratch_json)
        if not ans.startswith("ok"):
            self.opened = None
            return ans
        self.opened = key
        return ""

    def preview(self, doc, frame):
        """The frame rendered by the persistent ez2bga: (bmp bytes, error)."""
        try:
            err = self._ensure(doc)
            if err:
                return None, err
            shot = os.path.join(self.scratch, "preview.bmp")
            ans = self._cmd("frame %d %s" % (frame, shot))
            self._last_frame = (frame, self.opened)
            if not ans.startswith("ok") or not os.path.exists(shot):
                return None, ans
            with open(shot, "rb") as f:
                return f.read(), ""
        except (OSError, RuntimeError) as e:
            self.proc = None
            return None, "renderer: %s" % e

    def lossy(self, bmp):
        """The frame as a JPEG for playback: 20x less to move and to collect
        per frame than the BMP, 2 ms to make. None without Pillow, and the
        caller sends the BMP instead."""
        try:
            import io
            from PIL import Image
        except ImportError:
            return None
        out = io.BytesIO()
        Image.open(io.BytesIO(bmp)).convert("RGB").save(out, "JPEG", quality=90)
        return out.getvalue()

    def boxes(self, doc, frame):
        """Every layer's drawn quad at the frame, as the port places it:
        [{layer, xy:[x0,y0,...x3,y3], tw, th, cell, rot}]."""
        if self.is_scene:
            return self.scene_boxes(doc, frame)
        try:
            if self._ensure(doc):
                return []
            out = []
            for l in self._cmd("boxes %d" % frame, until="end"):
                c = l.split()
                if c[0] == "box":
                    out.append({"layer": int(c[1]), "xy": [float(x) for x in c[2:10]],
                                "tw": int(c[10]), "th": int(c[11]), "cell": int(c[12]), "rot": float(c[13])})
            return out
        except (OSError, RuntimeError):
            self.proc = None
            return []

    def scene_boxes(self, doc, frame):
        """A scene's drawn quads at the tick, from the renderer's draw list
        (the section and record that drew each): [{layer: section, record,
        name, xy}]. The frame is rendered again only when the last one was
        another tick."""
        try:
            if self._ensure(doc):
                return []
            if getattr(self, "_last_frame", None) != (frame, self.opened):
                self._cmd("frame %d %s" % (frame, os.path.join(self.scratch, "preview.bmp")))
            out_f = os.path.join(self.scratch, "draws.jsonl")
            if not self._cmd("draws " + out_f).startswith("ok"):
                return []
            out = []
            with open(out_f, encoding="utf-8") as f:
                for line in f:
                    d = json.loads(line)
                    tag = d.get("clip") or ""
                    if not tag.startswith("scr:"):
                        continue
                    _, sec, rec, name = tag.split(":", 3)
                    out.append({"layer": int(sec), "record": int(rec), "name": name, "xy": d["xy"],
                                "tex": os.path.basename(d["tex"])})
            return out
        except (OSError, RuntimeError, ValueError):
            self.proc = None
            return []

    def add_asset(self, name, data, bg=None):
        """A dropped file as one or more .abm beside the theme's clip, for a
        layer's cells. Anything tools/editor/decode.py reads is taken, and an
        ANIMATED file (a GIF, an APNG, a video) becomes every one of its
        frames - which is what a layer that cycles cells wants.

        `bg`: "white" keys a near-white background to black, for the
        additive layers where black is the transparency. Returns
        ({names, w, h, frames, cells_per_tick}, error)."""
        if self.rel is None:
            return None, "no clip is open - a picture for a texture ROLE goes through /import"
        try:
            sys.path.insert(0, HERE)
            import hdpack
            from editor import decode
        except ImportError as e:
            return None, "a dropped picture needs Pillow (and tools/hdpack.py): %s" % e
        frames, how, err = decode.to_frames(self, [(name, data)], None, None)
        if frames is None:
            return None, err
        leaf = "".join(ch if ch.isalnum() or ch in "_-" else "_"
                       for ch in os.path.splitext(os.path.basename(name))[0]) or "dropped"
        w, h = frames[0].size
        names = []
        for i, im in enumerate(frames):
            if im.size != (w, h):
                im = im.resize((w, h))
            if bg == "white":
                im = decode.key_white(im)
            stem = leaf if len(frames) == 1 else "%s%04d" % (leaf, i)
            dst = os.path.join(os.path.dirname(self.theme_json), stem + ".abm")
            lo, hi = im.getextrema()[3]
            if lo != hi:
                hdpack.write_abm32(dst, im.tobytes(), w, h)
            else:
                from PIL import Image
                flat = Image.new("RGBA", im.size, (0, 0, 0, 255))
                flat.alpha_composite(im)
                hdpack.write_abm24(dst, flat.convert("RGB").tobytes(), w, h)
            names.append(stem + ".bmp")
        # how fast the cells advance: `anim_delta` is CELLS PER TICK, and a
        # dropped animation keeps its own speed (its frame delay, or 60 Hz)
        delay_ms = 0
        try:
            from PIL import Image
            probe = Image.open(io.BytesIO(data))
            delay_ms = probe.info.get("duration", 0) or 0
        except Exception:                                   # noqa: BLE001
            pass
        fps = self.doc.get("fps", 60) if isinstance(self.doc, dict) else 60
        per_tick = 1.0 if not delay_ms else max(0.01, round(1000.0 / (delay_ms * (fps or 60)), 3))
        self._clips = None
        return {"names": names, "name": names[0], "w": w, "h": h, "frames": len(names),
                "cells_per_tick": per_tick, "how": how}, ""

    def close(self):
        if self.composer:
            self.composer.close()
        for pr in (self.thumbproc,):
            if pr and pr.poll() is None:
                try:
                    pr.stdin.write("quit\n"); pr.stdin.flush(); pr.wait(timeout=5)
                except (OSError, subprocess.TimeoutExpired):
                    pr.kill()
        if self.proc and self.proc.poll() is None:
            try:
                self.proc.stdin.write("quit\n")
                self.proc.stdin.flush()
                self.proc.wait(timeout=5)
            except (OSError, subprocess.TimeoutExpired):
                self.proc.kill()

    def textures(self):
        """Files a record may name beside the clip or scene - the theme's folder
        and the game's: textures for a clip, clips (and textures) for a scene."""
        names = set()
        kinds = ("str", "abm", "bmp") if self.is_scene else ("abm", "bmp", "dds", "png")
        for d in (os.path.dirname(self.theme_json),
                  os.path.dirname(self.game_file) if self.game_file else None):
            if d and os.path.isdir(d):
                for n in os.listdir(d):
                    if n.lower().rsplit(".", 1)[-1] in kinds:
                        names.add(n)
        # a scene's picker leads with the clips its records name
        return sorted(names, key=lambda n: (not n.lower().endswith(".str"), n.lower()))


UI_JS = r"""/* The editor pages' shared furniture, served at /ui.js (EDITOR-ROADMAP.md
   Q1 and Q4): the "the editor has ended" banner, a status line that does
   not block the page the way alert() did, and a spinner for the routes
   that take seconds. The confirm() dialogs STAY - a destructive action is
   still acknowledged; only the telling-you-afterwards is this. */
function notify(text, ok){
  if(text===undefined||text===null)text="";
  let t=document.getElementById("toast");
  if(!t){t=document.createElement("div");t.id="toast";
    t.style.cssText="position:fixed;left:10px;bottom:10px;z-index:100;max-width:60vw;white-space:pre-wrap;"+
      "padding:7px 10px;border-radius:4px;font:13px system-ui,sans-serif;box-shadow:0 2px 8px #0008;cursor:pointer";
    t.onclick=()=>{t.hidden=true;};document.body.appendChild(t);}
  clearTimeout(t._fade);
  t.textContent=text;t.hidden=!text;
  t.style.background=ok===false?"#7a1a1a":"#24406a";
  t.style.color=ok===false?"#fee":"#dde";
  /* an error stays until the next action; a note goes by itself */
  if(ok!==false&&text)t._fade=setTimeout(()=>{t.hidden=true;},6000);
  return t;}
/* A spinner with what it is waiting for, and how long it usually takes.
   Returns the function that ends it. */
function busy(label, seconds){
  let b=document.getElementById("busy");
  if(!b){b=document.createElement("div");b.id="busy";
    b.style.cssText="position:fixed;right:10px;bottom:10px;z-index:100;display:flex;gap:8px;align-items:center;"+
      "padding:7px 10px;border-radius:4px;background:#262a33;color:#cde;font:13px system-ui,sans-serif;box-shadow:0 2px 8px #0008";
    const sp=document.createElement("div");sp.id="busyspin";
    sp.style.cssText="width:12px;height:12px;border:2px solid #557;border-top-color:#9cf;border-radius:50%;animation:ez2spin .8s linear infinite";
    const st=document.createElement("style");st.textContent="@keyframes ez2spin{to{transform:rotate(360deg)}}";
    document.head.appendChild(st);const tx=document.createElement("span");tx.id="busytext";
    b.append(sp,tx);document.body.appendChild(b);}
  b.hidden=false;
  const t0=Date.now();
  const paint=()=>{const el=Date.now()-t0;
    document.getElementById("busytext").textContent=
      label+(seconds?"  (about "+seconds+" s":"  (")+(el>1500?", "+(el/1000).toFixed(0)+" s so far)":seconds?")":")");};
  paint();b._tick=setInterval(paint,500);
  return ()=>{clearInterval(b._tick);b.hidden=true;};}
/* Q1: the server can end (the idle exit, or Ctrl+C in its terminal). Say so
   instead of letting every button fail silently. */
function editorGone(on){let d=document.getElementById("gone");
  if(!d){d=document.createElement("div");d.id="gone";
    d.style.cssText="position:fixed;left:0;right:0;top:0;z-index:99;background:#7a1a1a;color:#fee;padding:6px 10px;font:13px system-ui,sans-serif";
    d.textContent="the editor has ended - run ./clipedit.sh again, then reload this page";
    document.body.appendChild(d);}
  d.hidden=!on;}
setInterval(()=>fetch("/ping").then(r=>editorGone(!r.ok)).catch(()=>editorGone(true)),5000);
"""


PAGE = r"""<!doctype html>
<html><head><meta charset="utf-8"><title>clipedit</title>
<style>
 body{margin:0;font:13px system-ui,sans-serif;background:#1b1d22;color:#ddd;display:grid;
      grid-template-rows:auto 1fr auto;grid-template-columns:150px 1fr 330px;height:100vh}
 #bar{grid-column:1/4;padding:6px 10px;background:#262a33;display:flex;gap:10px;align-items:center;flex-wrap:wrap}
 #bar input[type=range]{flex:1;min-width:200px}
 button{background:#3a4152;color:#eee;border:1px solid #555;border-radius:3px;padding:4px 10px;cursor:pointer}
 button:hover{background:#4a5266} button:disabled{opacity:.4;cursor:default}
 #layers{overflow:auto;border-right:1px solid #333;padding:6px}
 #layers div.l{padding:4px 6px;cursor:pointer;border-radius:3px;white-space:nowrap}
 #layers div.l.sel{background:#3a5a8a}
 #mid{display:flex;flex-direction:column;min-width:0}
 #preview{flex:1;display:flex;align-items:center;justify-content:center;background:#000;min-height:0;position:relative;overflow:auto}
 #shot{image-rendering:pixelated;display:block}
 #ov{position:absolute;left:0;top:0;cursor:crosshair}
 #preview.drop{outline:3px dashed #9ab;outline-offset:-3px}
 #tlwrap{flex:0 0 auto;overflow:auto;background:#111;max-height:40%}
 #timeline{display:block}
 #props{overflow:auto;border-left:1px solid #333;padding:6px}
 #props label{display:grid;grid-template-columns:78px 1fr;gap:6px;margin:3px 0;align-items:center}
 #props .pair{display:grid;grid-template-columns:78px 1fr 1fr;gap:6px;margin:3px 0;align-items:center}
 #props .quad{display:grid;grid-template-columns:36px 1fr 1fr 36px 1fr 1fr;gap:4px;margin:3px 0;align-items:center}
 #props .rgba{display:grid;grid-template-columns:14px 1fr 14px 1fr 14px 1fr 14px 1fr;gap:4px;margin:3px 0;align-items:center}
 #props input,#props select{background:#111;color:#eee;border:1px solid #444;padding:2px 4px;width:100%;box-sizing:border-box}
 #props input[type=color]{padding:0;height:22px}
 #props input[type=checkbox]{width:auto;justify-self:start}
 #status{grid-column:1/4;padding:4px 10px;background:#262a33;color:#9c9;white-space:pre}
 h4{margin:8px 0 4px;color:#9ab}
 .tex{padding:2px 4px;cursor:pointer}.tex.sel{background:#3a5a8a}
 .row{display:flex;gap:6px;margin:4px 0;flex-wrap:wrap}
</style><script src="/ui.js"></script></head><body>
<div id="bar">
 <button onclick="if(!dirty||confirm('unsaved edits - open another clip?'))location.href='/?pick=1'" title="open another clip">&#9776;</button>
 <b id="title"></b>
 <button onclick="save()">Save (.str.json)</button>
 <button onclick="exportStr()">Export .str</button>
 <button id="undoB" onclick="undo()" title="Ctrl+Z">Undo</button><button id="redoB" onclick="redo()" title="Ctrl+Y">Redo</button>
 <label>frame <input id="frame" type="range" min="0" max="0" value="0" oninput="onFrame()"> <span id="fnum">0</span></label>
 <button id="playB" onclick="toggle()" title="Space">Play</button>
 <label><input id="loopP" type="checkbox" checked> loop</label>
 <label title="the frames before and after, faintly, over the picture (paused only)"><input id="onion" type="checkbox" onchange="schedulePreview()"> onion</label>
 <label>zoom <select id="zoom" onchange="applyZoom()"><option>50</option><option>75</option><option selected>100</option><option>125</option><option>150</option><option>200</option></select>%</label>
 <span id="onscreens"></span>
</div>
<div id="layers"></div>
<div id="mid"><div id="tlwrap"><canvas id="timeline" height="160"></canvas></div><div id="preview"><canvas id="shot" width="640" height="480"></canvas><canvas id="ov"></canvas></div></div>
<div id="props"></div>
<div id="status">ready</div>
<script>
let doc=null, sel={layer:0,key:-1}, drag=null, playing=false, previewTimer=null, dirty=false, scene=false;
/* THE FILE'S MODEL, AS THE ENGINE PLAYS IT (ez2/strplay.c): a KEYFRAME
   (frametype 0) sets a layer's state at its frame; the DELTA key (frametype
   1) at the same frame right after it is ADDED to that state every tick
   until the next keyframe - pos, quad, colour, rotation and uv - and its
   anim_type / anim_delta cycle the texture cell. A layer draws from its
   first keyframe to its LAST key and then retires. The page shows keyframes;
   the deltas are derived: "tween to next" makes the delta
   (next - this) / frames, off makes it zero (a hold). */
const BLENDS=[[0,"(default)"],[1,"Zero"],[2,"One"],[3,"SrcColor"],[4,"InvSrcColor"],[5,"SrcAlpha"],[6,"InvSrcAlpha"],[7,"DestAlpha"],[8,"InvDestAlpha"],[9,"DestColor"],[10,"InvDestColor"],[11,"SrcAlphaSat"]];
const ANIMS=[[0,"still (one cell)"],[1,"step by texture_id"],[2,"forward, stop at last"],[3,"forward, loop"],[4,"backward, loop"],[5,"ping-pong"]];
const EVFIELDS=["tick","type","name","deco"];
const TWEEN=["pos","quad","color","rotation","uv0"];
function rows(){return scene?doc.sections:doc.layers;}
function keysOf(i){return scene?doc.sections[i]:doc.layers[i].keys;}
function frameOf(k){return scene?(k.tick||0):(k.framenum||0);}
function setFrame(k,f){if(scene)k.tick=f;else k.framenum=f;}
function totalFrames(){if(!scene)return Math.max(1,doc.frame_count||1);let m=0;doc.sections.forEach(s=>s.forEach(e=>{m=Math.max(m,e.tick||0);}));return m+600;}
function curFrame(){return +document.getElementById("frame").value;}
/* keyframes of a layer, in order; the delta that follows one (made if absent) */
function kfs(L){return L.keys.filter(k=>k.frametype===0).sort((a,b)=>(a.framenum||0)-(b.framenum||0));}
function zeroDelta(f){return {framenum:f,frametype:1,pos:[0,0],uv0:[0,0,0,0],uv1:[0,0,0,0],quad:[0,0,0,0,0,0,0,0],texture_id:0,anim_type:0,anim_delta:"inf",rotation:0,color:[0,0,0,0],src_blend:0,dst_blend:0,stage_mode:0};}
function deltaOf(L,k){const i=L.keys.indexOf(k);const d=L.keys[i+1];if(d&&d.frametype===1&&(d.framenum||0)===(k.framenum||0))return d;
  const z=zeroDelta(k.framenum||0);L.keys.splice(i+1,0,z);return z;}
function isTween(d){return d.pos.some(v=>v)||d.quad.some(v=>v)||d.color.some(v=>v)||!!d.rotation||d.uv0.some(v=>v);}
function sortKeys(L){/* keyframes by frame, each delta right after its keyframe */
  const out=[];kfs(L).forEach(k=>{const d=deltaOf(L,k);out.push(k,d);});L.keys.filter(k=>!out.includes(k)).forEach(k=>out.push(k));L.keys=out;}
function retween(L){/* every tweened keyframe's delta re-derived from its successor */
  const K=kfs(L);K.forEach((k,i)=>{const d=deltaOf(L,k);if(!isTween(d)&&!k._tween)return;const n=K[i+1];
    if(!n){TWEEN.forEach(f=>{d[f]=Array.isArray(k[f])?k[f].map(()=>0):0;});k._tween=false;return;}
    const fr=Math.max(1,(n.framenum||0)-(k.framenum||0));
    d.pos=[(n.pos[0]-k.pos[0])/fr,(n.pos[1]-k.pos[1])/fr];d.quad=k.quad.map((v,j)=>(n.quad[j]-v)/fr);
    d.color=k.color.map((v,j)=>(n.color[j]-v)/fr);d.rotation=((n.rotation||0)-(k.rotation||0))/fr;d.uv0=k.uv0.map((v,j)=>(n.uv0[j]-v)/fr);});}
function activeKf(L,f){const K=kfs(L);let b=null;K.forEach(k=>{if((k.framenum||0)<=f)b=k;});return b||K[0]||null;}
/* undo / redo: whole-document snapshots around every mutation */
const undoS=[],redoS=[];
function snap(){undoS.push(JSON.stringify(doc));if(undoS.length>200)undoS.shift();redoS.length=0;btns();}
function btns(){document.getElementById("undoB").disabled=!undoS.length;document.getElementById("redoB").disabled=!redoS.length;}
function restore(js){doc=JSON.parse(js);sel.key=-1;dirty=true;docSent=false;renderLayers();renderTimeline();renderProps();schedulePreview();btns();}
function undo(){if(!undoS.length)return;redoS.push(JSON.stringify(doc));restore(undoS.pop());}
function redo(){if(!redoS.length)return;undoS.push(JSON.stringify(doc));restore(redoS.pop());}
function mutate(fn){snap();fn();dirty=true;docSent=false;renderLayers();renderTimeline();renderProps();schedulePreview();saveDraft();}
/* Q2: THE DRAFT. Every edit is written to localStorage (a clip doc is
   10 KB, even Title.str's 450 cells), so a crash or a closed tab does not
   lose the work since the last Save; `load()` offers to restore it. */
let draftT=null;
function draftKey(){return "draft:"+(document.getElementById("title").textContent.split("  (")[0]);}
function saveDraft(){clearTimeout(draftT);draftT=setTimeout(()=>{
  try{localStorage.setItem(draftKey(),JSON.stringify({t:Date.now(),doc:stripped()}));}catch(e){}},500);}
function clearDraft(){clearTimeout(draftT);try{localStorage.removeItem(draftKey());}catch(e){}}
function offerDraft(loaded){
  let d=null;try{d=JSON.parse(localStorage.getItem(draftKey())||"null");}catch(e){}
  if(!d||!d.doc||d.doc===loaded)return;
  const bar=document.createElement("div");
  bar.style.cssText="position:fixed;left:0;right:0;top:0;z-index:98;background:#6a5a1a;color:#fe8;padding:6px 10px;font:13px system-ui,sans-serif;display:flex;gap:10px;align-items:center";
  const when=new Date(d.t).toLocaleTimeString();
  bar.append("an unsaved draft from "+when+" is in this browser");
  const yes=document.createElement("button");yes.textContent="restore it";
  yes.onclick=()=>{snap();doc=JSON.parse(d.doc);dirty=true;docSent=false;bar.remove();
    document.getElementById("frame").max=Math.max(1,totalFrames()-1);
    renderLayers();renderTimeline();renderProps();schedulePreview();st("draft restored - Save writes it to the theme");};
  const no=document.createElement("button");no.textContent="discard";
  no.onclick=()=>{clearDraft();bar.remove();};
  bar.append(yes,no);document.body.appendChild(bar);}
async function load(){
  const r=await fetch("/clip"); const j=await r.json(); doc=j.json; scene=(doc.format==="scr");
  document.getElementById("title").textContent=j.path+(scene?"  (scene: ticks at 60 Hz)":"");
  if(!scene)doc.layers.forEach(L=>{kfs(L).forEach(k=>{k._tween=isTween(deltaOf(L,k));});sortKeys(L);});
  const fr=document.getElementById("frame"); fr.max=Math.max(1,totalFrames()-1);
  renderLayers(); renderTimeline(); renderProps(); preview(); btns();
  offerDraft(stripped());
}
function st(s,ok=true){const e=document.getElementById("status");e.textContent=s;e.style.color=ok?"#9c9":"#f88";}
function renderLayers(){
  const el=document.getElementById("layers"); el.innerHTML=scene?"<h4>sections</h4>":"<h4>layers</h4>";
  rows().forEach((L,i)=>{const d=document.createElement("div");d.className="l"+(i===sel.layer?" sel":"");
    /* ROW 0 IS THE CLEAR COLOUR, not a sprite: the engine fills the screen
       with its colour and never draws its texture (scene/bga.c section_draw,
       @0x403940). Saying so is what stops a drop disappearing into it. */
    d.textContent=scene?`${i}: ${L.length} events`
      :(i===0?`Layer 0  (clear colour, not a sprite)`:`Layer ${i}  (${L.textures.length} tex, ${kfs(L).length} keys)`);
    if(!scene&&i===0)d.title="the clip's background colour: the engine fills the screen with this row's colour and draws no texture from it";
    d.onclick=()=>{sel={layer:i,key:-1};renderLayers();renderTimeline();renderProps();drawOverlay();};
    if(!scene&&i>0){ /* layer 0 is the clear colour: it stays first */
      d.draggable=true;d.title="drag to reorder: the order is the draw order";
      d.ondragstart=e=>{e.dataTransfer.setData("text/x-layer",String(i));};
      d.ondragover=e=>{if([...e.dataTransfer.types].includes("text/x-layer")){e.preventDefault();d.style.outline="2px dashed #6cf";}};
      d.ondragleave=()=>{d.style.outline="";};
      d.ondrop=e=>{e.preventDefault();d.style.outline="";const from=+e.dataTransfer.getData("text/x-layer");if(!from||from===i)return;
        mutate(()=>{const [L]=doc.layers.splice(from,1);doc.layers.splice(i,0,L);sel={layer:i,key:-1};multi.clear();});};}
    if(scene){d.ondragover=e=>{e.preventDefault();d.style.outline="2px dashed #fc6";};d.ondragleave=()=>{d.style.outline="";};
      d.ondrop=e=>{e.preventDefault();d.style.outline="";const name=e.dataTransfer.getData("text/x-clip");if(!name)return;
        mutate(()=>{doc.sections[i].push({tick:curFrame(),type:"clip",name});doc.sections[i].sort((a,b)=>(a.tick||0)-(b.tick||0));
          sel={layer:i,key:doc.sections[i].findIndex(k=>k.name===name&&k.tick===curFrame())};});};}
    el.appendChild(d);});
  if(scene){
    const h=document.createElement("h4");h.textContent="clips - drag onto a section: a record at this tick";el.appendChild(h);
    (window.texlist||[]).filter(n=>/\.str$/i.test(n)).forEach(n=>{const c=document.createElement("div");c.className="l";c.draggable=true;c.title=n;
      c.style.display="flex";c.style.gap="4px";c.style.alignItems="center";
      const im=document.createElement("img");im.src="/thumb?path="+encodeURIComponent(sceneDir()+n);im.style.width="48px";im.style.height="36px";im.style.background="#000";im.onerror=()=>{im.style.visibility="hidden";};
      c.append(im,n);c.ondragstart=e=>{e.dataTransfer.setData("text/x-clip",n);};el.appendChild(c);});
    return;}
  const b=document.createElement("button");b.textContent="+ layer";b.style.marginTop="8px";
  b.onclick=()=>mutate(()=>{doc.layers.push({textures:[],keys:[]});sel={layer:doc.layers.length-1,key:-1};});el.appendChild(b);
  const b2=document.createElement("button");b2.textContent="- layer";b2.style.marginLeft="6px";
  b2.onclick=()=>{if(doc.layers.length>1)mutate(()=>{doc.layers.splice(sel.layer,1);sel={layer:Math.max(0,sel.layer-1),key:-1};});};el.appendChild(b2);
  const b3=document.createElement("button");b3.textContent="duplicate";b3.style.marginTop="6px";
  b3.onclick=()=>mutate(()=>{doc.layers.splice(sel.layer+1,0,JSON.parse(JSON.stringify(doc.layers[sel.layer])));sel={layer:sel.layer+1,key:-1};});el.appendChild(b3);
}
/* THE TIMELINE: a row per layer, a dot per keyframe, a bar from a keyframe to
   the next key (the layer retires at its last key). Click a row: that frame
   and layer; click a dot: that key; drag a dot: move it in time;
   double-click a row: a new keyframe there. */
function tlGeom(){const c=document.getElementById("timeline");const w=Math.max(c.parentElement.clientWidth,totalFrames()*4+60);c.width=w;
  const rowH=22;c.height=30+rows().length*rowH;return {c,w,left:64,rowH,frames:totalFrames()};}
function xOf(g,f){return g.left+(f/g.frames)*(g.w-g.left-10);}
function fOf(g,x){return Math.max(0,Math.min(g.frames-1,Math.round((x-g.left)/(g.w-g.left-10)*g.frames)));}
let tlCache=null, tlKey="";
function renderTimeline(){
  /* the rows, bars and dots are drawn once per change into an offscreen
     canvas; a frame step only blits it and draws the playhead */
  const g=tlGeom();const key=[g.w,g.c.height,sel.layer,sel.key,rows().length,multi.size,playing?"":stripped().length].join("|");
  if(!tlCache||tlKey!==key||!playing){tlCache=document.createElement("canvas");tlCache.width=g.w;tlCache.height=g.c.height;tlKey=key;renderTimelineStatic(g,tlCache.getContext("2d"));}
  const ctx=g.c.getContext("2d");ctx.drawImage(tlCache,0,0);
  const cur=curFrame(); ctx.strokeStyle="#f55";ctx.beginPath();ctx.moveTo(xOf(g,cur),14);ctx.lineTo(xOf(g,cur),g.c.height);ctx.stroke();
  ctx.fillStyle="#f55";ctx.fillRect(xOf(g,cur)-14,0,28,14);ctx.fillStyle="#fff";ctx.font="11px system-ui";ctx.fillText(cur,xOf(g,cur)-10,11);
}
function renderTimelineStatic(g,ctx){
  ctx.fillStyle="#111";ctx.fillRect(0,0,g.w,g.c.height);ctx.font="11px system-ui";
  const step=Math.max(1,Math.pow(10,Math.floor(Math.log10(g.frames/8))));
  for(let f=0;f<=g.frames;f+=step){const x=xOf(g,f);ctx.strokeStyle="#2a2a2a";ctx.beginPath();ctx.moveTo(x,18);ctx.lineTo(x,g.c.height);ctx.stroke();ctx.fillStyle="#777";ctx.fillText(f,x+2,12);}
  rows().forEach((L,i)=>{const y=30+i*g.rowH+g.rowH/2; ctx.fillStyle=i===sel.layer?"#cde":"#777";ctx.fillText((scene?"sec ":"Layer ")+i,4,y+4);
    ctx.fillStyle=i===sel.layer?"#1e2430":"#161616";ctx.fillRect(g.left,y-g.rowH/2+1,g.w-g.left-10,g.rowH-2);
    const K=scene?keysOf(i):kfs(L);
    if(!scene){K.forEach((k,j)=>{const nx=(j+1<K.length)?xOf(g,frameOf(K[j+1])):xOf(g,frameOf(k))+2;
      ctx.fillStyle=k._tween?"#4a6a8a":"#555";ctx.fillRect(xOf(g,frameOf(k)),y-5,Math.max(2,nx-xOf(g,frameOf(k))),10);});}
    K.forEach((k,j)=>{const x=xOf(g,frameOf(k));const on=(i===sel.layer&&selKey()===k);
      if(multi.has(k)){ctx.strokeStyle="#fa3";ctx.lineWidth=2;ctx.beginPath();ctx.arc(x,y,7,0,6.283);ctx.stroke();ctx.lineWidth=1;}
      ctx.fillStyle=on?"#ff8":(scene?({clip:"#6c9",loop:"#6cf",control:"#c66",flag:"#fc6",cloth:"#c9f"}[k.type]||"#999"):"#ddd");
      ctx.beginPath();ctx.arc(x,y,on?5:4,0,6.283);ctx.fill();});});
}
function selKey(){if(sel.key<0)return null;return scene?keysOf(sel.layer)[sel.key]:kfs(doc.layers[sel.layer])[sel.key];}
function hit(ev){const g=tlGeom();const r=g.c.getBoundingClientRect();const x=ev.clientX-r.left,y=ev.clientY-r.top;
  const li=Math.floor((y-30)/g.rowH); if(li<0||li>=rows().length)return {layer:-1,frame:fOf(g,x)};
  const K=scene?keysOf(li):kfs(doc.layers[li]);let best=-1,bd=7; K.forEach((k,j)=>{const d=Math.abs(xOf(g,frameOf(k))-x);if(d<bd){bd=d;best=j;}});
  return {layer:li,key:best,frame:fOf(g,x)};}
const tl=document.getElementById("timeline");
/* MULTI-SELECT: ctrl-click dots (any layers) to gather them; dragging one of
   them moves them all by the same number of frames. */
const multi=new Set();
function keyLayer(k){return scene?doc.sections.findIndex(S=>S.includes(k)):doc.layers.findIndex(L=>L.keys.includes(k));}
tl.onmousedown=ev=>{const h=hit(ev);
  if(h.layer<0){document.getElementById("frame").value=h.frame;onFrame();return;}
  if(ev.shiftKey||ev.detail===2){addKeyAt(h.layer,h.frame);return;}
  if((ev.ctrlKey||ev.metaKey)&&h.key>=0){const K=scene?keysOf(h.layer):kfs(doc.layers[h.layer]);const k=K[h.key];
    const cur=selKey();if(cur&&multi.size===0&&cur!==k)multi.add(cur);   /* the key already selected joins */
    if(multi.has(k))multi.delete(k);else multi.add(k);
    sel={layer:h.layer,key:h.key};tlKey="";renderTimeline();renderProps();st(multi.size+" keys selected - drag one to move them together");return;}
  sel={layer:h.layer,key:h.key};
  if(h.key<0){multi.clear();document.getElementById("frame").value=h.frame;onFrame();}
  else{const k=selKey();if(!multi.has(k))multi.clear();
    drag={layer:h.layer,key:h.key,moved:false,k,f0:frameOf(k),group:[...multi].map(x=>({x,f0:frameOf(x),layer:keyLayer(x)}))};
    document.getElementById("frame").value=frameOf(k);onFrame();}
  tlKey="";renderLayers();renderTimeline();renderProps();drawOverlay();};
tl.onmousemove=ev=>{if(!drag)return;const g=tlGeom();const r=g.c.getBoundingClientRect();const f=fOf(g,ev.clientX-r.left);
  const k=drag.k; if(k&&frameOf(k)!==f){if(!drag.moved){snap();drag.moved=true;}
    if(drag.group.length>1){const dd=f-drag.f0;const lo=Math.min(...drag.group.map(e=>e.f0));const d2=Math.max(dd,-lo);
      drag.group.forEach(e=>moveKey(e.layer,e.x,e.f0+d2));}
    else moveKey(drag.layer,k,f);
    dirty=true;docSent=false;tlKey="";renderTimeline();renderProps();schedulePreview();}};
window.addEventListener("mouseup",()=>{if(drag){if(!scene){const ls=new Set([drag.layer].concat(drag.group.map(e=>e.layer)));
      ls.forEach(li=>{const L=doc.layers[li];sortKeys(L);retween(L);});sel.key=kfs(doc.layers[drag.layer]).indexOf(drag.k);}
    drag=null;docSent=false;tlKey="";renderTimeline();renderProps();schedulePreview();}});
function moveKey(li,k,f){if(scene){k.tick=f;return;}const L=doc.layers[li];const d=deltaOf(L,k);k.framenum=f;d.framenum=f;}
function addKeyAt(li,f){if(scene){mutate(()=>{doc.sections[li].push({tick:f,type:"clip",name:""});sel={layer:li,key:doc.sections[li].length-1};});return;}
  const L=doc.layers[li];if(kfs(L).some(k=>(k.framenum||0)===f)){sel={layer:li,key:kfs(L).findIndex(k=>(k.framenum||0)===f)};renderTimeline();renderProps();return;}
  mutate(()=>{/* the new keyframe carries the state the layer shows at f (the active keyframe plus its delta so far) */
    const a=activeKf(L,f);let k;
    if(a){k=JSON.parse(JSON.stringify(a));delete k._tween;const d=deltaOf(L,a);const n=f-(a.framenum||0);
      if(n>0&&isTween(d)){k.pos=[a.pos[0]+d.pos[0]*n,a.pos[1]+d.pos[1]*n];k.quad=a.quad.map((v,j)=>v+d.quad[j]*n);k.color=a.color.map((v,j)=>Math.max(0,Math.min(255,v+d.color[j]*n)));k.rotation=(a.rotation||0)+d.rotation*n;k.uv0=a.uv0.map((v,j)=>v+d.uv0[j]*n);}
      k.pos=k.pos.map(Math.round);k.quad=k.quad.map(Math.round);k.color=k.color.map(Math.round);k.rotation=Math.round(k.rotation||0);}
    else{k={framenum:f,frametype:0,pos:[320,240],uv0:[0,0,1,1],uv1:[0,0,1,1],quad:[-64,64,64,-64,-64,-64,64,64],texture_id:0,anim_type:0,anim_delta:"inf",rotation:0,color:[255,255,255,255],src_blend:5,dst_blend:6,stage_mode:0};}
    k.framenum=f;k._tween=false;const nd=zeroDelta(f);if(a){const ad=deltaOf(L,a);nd.anim_type=ad.anim_type;nd.anim_delta=ad.anim_delta;}
    L.keys.push(k,nd);sortKeys(L);retween(L);sel={layer:li,key:kfs(L).indexOf(k)};});}
/* THE PROPERTIES of the selected keyframe - the reference editor's panel:
   frame, colour, blends, offset, angle, the four corners, texture, anim
   and delay, plus the tween switch. */
function num(v,d=0){const n=Number(v);return isNaN(n)?d:n;}
function field(el,name,get,set,type="number",attrs={}){const lab=document.createElement("label");lab.textContent=name;const inp=document.createElement("input");inp.type=type;Object.assign(inp,attrs);
  inp.value=get();inp.onchange=()=>mutate(()=>set(inp.value));lab.appendChild(inp);el.appendChild(lab);return inp;}
function pair(el,name,get,set){const w=document.createElement("div");w.className="pair";const t=document.createElement("span");t.textContent=name;w.appendChild(t);
  [0,1].forEach(i=>{const inp=document.createElement("input");inp.type="number";inp.value=get()[i];inp.onchange=()=>mutate(()=>{const v=get().slice();v[i]=num(inp.value);set(v);});w.appendChild(inp);});el.appendChild(w);}
function selectF(el,name,opts,get,set){const lab=document.createElement("label");lab.textContent=name;const s=document.createElement("select");
  opts.forEach(([v,t])=>{const o=document.createElement("option");o.value=v;o.textContent=t;if(String(get())===String(v))o.selected=true;s.appendChild(o);});
  s.onchange=()=>mutate(()=>set(s.value));lab.appendChild(s);el.appendChild(lab);return s;}
function renderProps(){
  const el=document.getElementById("props"); el.innerHTML="";
  if(scene){renderSceneProps(el);return;}
  const L=doc.layers[sel.layer]; if(!L)return;
  el.insertAdjacentHTML("beforeend","<h4>clip</h4>");
  field(el,"max frame",()=>doc.frame_count,v=>{doc.frame_count=Math.max(1,num(v,1));document.getElementById("frame").max=doc.frame_count-1;});
  field(el,"fps",()=>doc.fps,v=>{doc.fps=Math.max(1,num(v,60));});
  el.insertAdjacentHTML("beforeend","<h4>layer "+sel.layer+" textures</h4>");
  L.textures.forEach((t,i)=>{const d=document.createElement("div");d.className="tex";d.textContent=i+": "+t;
    d.onclick=()=>{const k=selKey();if(k)mutate(()=>{k.texture_id=i;});};
    const x=document.createElement("span");x.textContent=" ✖";x.style.cursor="pointer";x.onclick=e=>{e.stopPropagation();mutate(()=>{L.textures.splice(i,1);});};d.appendChild(x);el.appendChild(d);});
  const pick=document.createElement("select");pick.innerHTML="<option value=''>+ add texture...</option>";
  (window.texlist||[]).forEach(n=>{const o=document.createElement("option");o.value=n;o.textContent=n;pick.appendChild(o);});
  pick.onchange=()=>{if(pick.value)mutate(()=>{L.textures.push(pick.value);});};el.appendChild(pick);
  const rowB=document.createElement("div");rowB.className="row";
  const addB=document.createElement("button");addB.textContent="+ key at "+curFrame();addB.onclick=()=>addKeyAt(sel.layer,curFrame());rowB.appendChild(addB);
  const k=selKey();
  if(k){const del=document.createElement("button");del.textContent="delete key";del.onclick=()=>mutate(()=>{const d=deltaOf(L,k);L.keys=L.keys.filter(x=>x!==k&&x!==d);sel.key=-1;retween(L);});rowB.appendChild(del);}
  el.appendChild(rowB);
  if(!k){el.insertAdjacentHTML("beforeend","<h4>no key selected</h4><div>click a dot on the timeline, or drag a sprite on the picture (that edits the key active at the frame); double-click a row for a new key; Ctrl+V pastes a copied key at the frame</div>");
    const pb=document.createElement("button");pb.textContent="paste at frame";pb.onclick=pasteKey;el.appendChild(pb);return;}
  const d=deltaOf(L,k);const K=kfs(L);const idx=K.indexOf(k);
  el.insertAdjacentHTML("beforeend","<h4>key "+idx+" of layer "+sel.layer+"</h4>");
  field(el,"frame",()=>k.framenum||0,v=>{moveKey(sel.layer,k,Math.max(0,num(v)|0));sortKeys(L);retween(L);sel.key=kfs(L).indexOf(k);});
  const tw=document.createElement("label");tw.innerHTML="tween to next";const cb=document.createElement("input");cb.type="checkbox";cb.checked=!!k._tween;cb.disabled=idx>=K.length-1;
  cb.onchange=()=>mutate(()=>{k._tween=cb.checked;if(!cb.checked){TWEEN.forEach(f=>{d[f]=Array.isArray(k[f])?k[f].map(()=>0):0;});}retween(L);});tw.appendChild(cb);el.appendChild(tw);
  if(idx<K.length-1){const er=document.createElement("div");er.className="row";
    const en=document.createElement("input");en.type="number";en.value=6;en.min=2;en.style.width="48px";en.title="pieces";
    const eb=document.createElement("button");eb.textContent="ease to next";eb.title="the move to the next keyframe on an ease-in-out curve, in this many linear pieces";
    eb.onclick=()=>easeToNext(num(en.value,6)|0);er.append(eb,en);el.appendChild(er);}
  const cr0=document.createElement("div");cr0.className="row";
  const cb1=document.createElement("button");cb1.textContent="copy key";cb1.title="Ctrl+C - with its tween; paste into any layer or clip";cb1.onclick=copyKey;
  const cb2=document.createElement("button");cb2.textContent="paste at frame";cb2.title="Ctrl+V - at the current frame of the selected layer";cb2.onclick=pasteKey;
  cr0.append(cb1,cb2);el.appendChild(cr0);
  const cl=document.createElement("div");cl.className="pair";cl.innerHTML="<span>colour</span>";const cp=document.createElement("input");cp.type="color";
  const hex=n=>("0"+Math.max(0,Math.min(255,Math.round(n))).toString(16)).slice(-2);cp.value="#"+hex(k.color[0])+hex(k.color[1])+hex(k.color[2]);
  cp.onchange=()=>mutate(()=>{k.color[0]=parseInt(cp.value.slice(1,3),16);k.color[1]=parseInt(cp.value.slice(3,5),16);k.color[2]=parseInt(cp.value.slice(5,7),16);retween(L);});
  const al=document.createElement("input");al.type="number";al.value=k.color[3];al.title="alpha";al.onchange=()=>mutate(()=>{k.color[3]=num(al.value);retween(L);});cl.appendChild(cp);cl.appendChild(al);el.appendChild(cl);
  const cr=document.createElement("div");cr.className="rgba";["R","G","B","A"].forEach((n,i)=>{const t=document.createElement("span");t.textContent=n;cr.appendChild(t);const inp=document.createElement("input");inp.type="number";inp.value=k.color[i];inp.onchange=()=>mutate(()=>{k.color[i]=num(inp.value);retween(L);});cr.appendChild(inp);});el.appendChild(cr);
  selectF(el,"blend src",BLENDS,()=>k.src_blend||0,v=>{k.src_blend=num(v);});
  selectF(el,"blend dst",BLENDS,()=>k.dst_blend||0,v=>{k.dst_blend=num(v);});
  pair(el,"offset",()=>k.pos,v=>{k.pos=v;retween(L);});
  const ang=field(el,"angle",()=>k.rotation||0,v=>{k.rotation=num(v);retween(L);});ang.title="1024 = one turn ("+(((k.rotation||0)*360/1024).toFixed(1))+" deg)";
  const q=document.createElement("div");q.className="quad";
  ["P1","P2","P3","P4"].forEach((n,i)=>{const t=document.createElement("span");t.textContent=n;q.appendChild(t);
    [0,4].forEach(o=>{const inp=document.createElement("input");inp.type="number";inp.value=k.quad[i+o];inp.onchange=()=>mutate(()=>{k.quad[i+o]=num(inp.value);retween(L);});q.appendChild(inp);});});
  el.appendChild(q);
  selectF(el,"texture",L.textures.map((t,i)=>[i,i+": "+t]),()=>k.texture_id|0,v=>{k.texture_id=num(v);});
  selectF(el,"anim",ANIMS,()=>d.anim_type||0,v=>{d.anim_type=num(v);});
  field(el,"delay",()=>d.anim_delta,v=>{const n=Number(v);d.anim_delta=(v===""||v==="inf"||isNaN(n))?"inf":n;},"text");
  const uv=document.createElement("div");uv.className="quad";["u","v","w","h"].forEach((n,i)=>{const t=document.createElement("span");t.textContent="uv "+n;uv.appendChild(t);const inp=document.createElement("input");inp.type="number";inp.step="0.01";inp.value=k.uv0[i];inp.onchange=()=>mutate(()=>{k.uv0[i]=num(inp.value);retween(L);});uv.appendChild(inp);if(i%2)uv.appendChild(document.createElement("span"));});el.appendChild(uv);
  field(el,"stage mode",()=>k.stage_mode||0,v=>{k.stage_mode=num(v)|0;});
  if(isTween(d)){el.insertAdjacentHTML("beforeend","<h4>per-frame delta (derived)</h4><div style='color:#9ab'>offset "+d.pos.map(v=>v.toFixed(2)).join(", ")+"  angle "+d.rotation.toFixed(2)+"<br>colour "+d.color.map(v=>v.toFixed(2)).join(", ")+"</div>");}
}
function renderSceneProps(el){
  const K=keysOf(sel.layer); el.insertAdjacentHTML("beforeend","<h4>section "+sel.layer+" - "+K.length+" events</h4>");
  if(sel.key<0){el.insertAdjacentHTML("beforeend","<div>click a marker; shift-click a row to add a clip record</div>");return;}
  const k=K[sel.key]; el.insertAdjacentHTML("beforeend","<h4>event "+sel.key+" @ tick "+k.tick+" ("+((k.tick||0)/60).toFixed(2)+" s)</h4>");
  if(k.name&&/\.str$/i.test(k.name)){const im=document.createElement("img");im.src="/thumb?big=1&path="+encodeURIComponent(sceneDir()+k.name);im.style.width="240px";im.style.background="#000";im.title="double-click: edit this clip";
    im.ondblclick=async()=>{if(dirty&&!confirm("unsaved edits to the scene - open the clip anyway?"))return;const r=await fetch("/open",{method:"POST",body:JSON.stringify({path:sceneDir()+k.name})});if(r.ok)location.reload();};el.appendChild(im);}
  EVFIELDS.forEach(f=>{if(f==="deco"&&!(k.type==="flag"||k.type==="cloth"))return;
    const lab=document.createElement("label");lab.textContent=f;let inp;
    if(f==="type"){inp=document.createElement("select");["control","clip","loop","flag","cloth"].forEach(t=>{const o=document.createElement("option");o.value=t;o.textContent=t;if(k.type===t)o.selected=true;inp.appendChild(o);});
      inp.onchange=()=>{k.type=inp.value;if((k.type==="flag"||k.type==="cloth")&&!k.deco)k.deco=new Array(28).fill(0);dirty=true;renderTimeline();renderProps();schedulePreview();};}
    else if(f==="name"){inp=document.createElement("select");const cur=k.name||"";const opts=[""].concat(window.texlist||[]);if(cur&&!opts.includes(cur))opts.push(cur);
      opts.forEach(n=>{const o=document.createElement("option");o.value=n;o.textContent=n||"(none)";if(n===cur)o.selected=true;inp.appendChild(o);});
      inp.onchange=()=>{k.name=inp.value;dirty=true;renderLayers();schedulePreview();};}
    else{inp=document.createElement("input");inp.value=Array.isArray(k[f])?k[f].join(", "):(k[f]===undefined?"":k[f]);
      inp.onchange=()=>{let v=inp.value.trim();if(f==="deco")v=v.split(",").map(x=>Number(x)|0);else v=Number(v)|0;k[f]=v;dirty=true;renderTimeline();renderProps();schedulePreview();};}
    lab.appendChild(inp);el.appendChild(lab);});
  const del=document.createElement("button");del.textContent="delete event";del.onclick=()=>{K.splice(sel.key,1);sel.key=-1;dirty=true;renderTimeline();renderProps();renderLayers();schedulePreview();};el.appendChild(del);
}
function onFrame(){const v=curFrame();document.getElementById("fnum").textContent=scene?(v+" ("+(v/60).toFixed(2)+" s)"):v;renderTimeline();if(!playing)renderProps();schedulePreview();}
/* LIVE PREVIEW: one request in flight at a time; a request that arrives
   while one runs is coalesced into the next, so a scrub or a drag never
   queues up behind stale frames. The frame is decoded straight into the
   canvas (createImageBitmap) - no blob URLs, nothing to leak when a frame
   is superseded before it has loaded. The boxes are asked only when not
   playing: they are for editing, and they doubled the traffic. */
let inflight=false, wantPreview=false, boxes=[], docSent=true;   /* the server loaded the same doc we did */
function stripped(){return JSON.stringify(doc,(k,v)=>k==="_tween"?undefined:v);}
function docBody(){if(docSent)return "";docSent=true;return stripped();}
function schedulePreview(){clearTimeout(previewTimer);previewTimer=setTimeout(preview,15);}
/* DRAGGING IS A HOT LOOP: a sprite drag re-renders on every mouse move, so
   it takes the same shortcuts playback does - the small JPEG instead of the
   1.2 MB BMP, no second round trip for the boxes (the quad being dragged is
   already known here), and no property panel rebuild. Everything exact is
   restored on mouseup. */
function busy(){return playing||!!dragBox||!!drag;}
async function preview(){if(inflight){wantPreview=true;return;}inflight=true;const f=curFrame();
  try{const body=docBody();const r=await fetch("/preview?frame="+f+(busy()?"&lossy=1":""),{method:"POST",body});
    if(!r.ok&&body===""){docSent=false;wantPreview=true;return;}   /* the server lost the doc (restart): resend */
    if(r.ok){const bm=await createImageBitmap(await r.blob());const c=document.getElementById("shot");const cx=c.getContext("2d");cx.globalAlpha=1;cx.drawImage(bm,0,0);bm.close();
      if(document.getElementById("onion").checked&&!playing){const mx=+document.getElementById("frame").max;
        for(const of of [f-1,f+1]){if(of<0||of>mx)continue;const ro=await fetch("/preview?frame="+of,{method:"POST",body:""});
          if(ro.ok){const ob=await createImageBitmap(await ro.blob());cx.globalAlpha=0.3;cx.drawImage(ob,0,0);ob.close();}}
        cx.globalAlpha=1;
        /* the renderer holds frame f again for the boxes */
        await fetch("/preview?frame="+f,{method:"POST",body:""});}
      if(!busy()){const rb=await fetch("/boxes?frame="+f,{method:"POST",body:""});boxes=rb.ok?await rb.json():[];}
      drawOverlay();}
    else st("preview: "+await r.text(),false);}
  finally{inflight=false;if(wantPreview){wantPreview=false;preview();}}}
function applyZoom(){const z=+document.getElementById("zoom").value/100;const img=document.getElementById("shot");img.style.width=(640*z)+"px";img.style.height=(480*z)+"px";drawOverlay();}
applyZoom();
/* THE OVERLAY: every layer's drawn quad, as the renderer places it, over the
   picture; the selected layer in red with its centre cross and corner
   handles, like the reference editor. */
function geom(){const img=document.getElementById("shot"),pv=document.getElementById("preview");
  const r=img.getBoundingClientRect(),p=pv.getBoundingClientRect();
  return {x:r.left-p.left+pv.scrollLeft,y:r.top-p.top+pv.scrollTop,w:r.width||640,h:r.height||480,sx:(r.width||640)/640,sy:(r.height||480)/480};}
function toScreen(g,x,y){return [x*g.sx,y*g.sy];}
function drawOverlay(){const ov=document.getElementById("ov"),g=geom();ov.style.left=g.x+"px";ov.style.top=g.y+"px";ov.width=g.w;ov.height=g.h;
  const ctx=ov.getContext("2d");ctx.clearRect(0,0,g.w,g.h);
  ctx.strokeStyle="rgba(255,255,255,0.25)";ctx.beginPath();ctx.moveTo(g.w/2,0);ctx.lineTo(g.w/2,g.h);ctx.moveTo(0,g.h/2);ctx.lineTo(g.w,g.h/2);ctx.stroke();
  boxes.forEach(b=>{const on=b.layer===sel.layer;ctx.strokeStyle=on?"#f33":"rgba(150,180,220,0.45)";ctx.lineWidth=on?2:1;
    ctx.beginPath();for(let i=0;i<4;i++){const [x,y]=toScreen(g,b.xy[i*2],b.xy[i*2+1]);if(i)ctx.lineTo(x,y);else ctx.moveTo(x,y);}ctx.closePath();ctx.stroke();
    if(on){ctx.fillStyle="#f33";for(let i=0;i<4;i++){const [x,y]=toScreen(g,b.xy[i*2],b.xy[i*2+1]);ctx.fillRect(x-4,y-4,8,8);}
      const cx=(b.xy[0]+b.xy[2]+b.xy[4]+b.xy[6])/4,cy=(b.xy[1]+b.xy[3]+b.xy[5]+b.xy[7])/4;const [sx,sy]=toScreen(g,cx,cy);
      ctx.strokeStyle="#f88";ctx.lineWidth=1;ctx.beginPath();ctx.moveTo(sx-8,sy);ctx.lineTo(sx+8,sy);ctx.moveTo(sx,sy-8);ctx.lineTo(sx,sy+8);ctx.stroke();
      const [lx,ly]=toScreen(g,b.xy[0],b.xy[1]);ctx.fillStyle="#f88";ctx.font="11px system-ui";
      ctx.fillText(scene?("section "+b.layer+"  "+b.name+"  ("+b.tex+")  double-click: edit the clip"):("layer "+b.layer+"  cell "+b.cell+"  "+b.tw+"x"+b.th),lx+4,ly-6);}});}
/* A SCENE'S BOXES: a click selects the section and the record playing at the
   tick; a double-click opens that record's clip in this editor. */
function liveRecord(sec,f){const K=keysOf(sec);let best=-1;K.forEach((k,j)=>{if((k.tick||0)<=f&&(best<0||(k.tick||0)>=(K[best].tick||0)))best=j;});return best;}
function sceneHit(ev){const g=geom();const r=ov0.getBoundingClientRect();const x=(ev.clientX-r.left)/g.sx,y=(ev.clientY-r.top)/g.sy;
  for(let i=boxes.length-1;i>=0;i--)if(inQuad(boxes[i],x,y))return boxes[i];return null;}
function sceneDir(){const p=document.getElementById("title").textContent.split("  (")[0];return p.replace(/[^\/]*$/,"");}
function inQuad(b,x,y){let c=false;for(let i=0,j=3;i<4;j=i++){const xi=b.xy[i*2],yi=b.xy[i*2+1],xj=b.xy[j*2],yj=b.xy[j*2+1];
  if(((yi>y)!==(yj>y))&&(x<(xj-xi)*(y-yi)/(yj-yi)+xi))c=!c;}return c;}
let dragBox=null;
const ov0=document.getElementById("ov");
ov0.ondblclick=async ev=>{if(!scene||!doc)return;const b=sceneHit(ev);if(!b)return;
  if(dirty&&!confirm("unsaved edits to the scene - open the clip anyway?"))return;
  const r=await fetch("/open",{method:"POST",body:JSON.stringify({path:sceneDir()+b.name})});if(r.ok)location.reload();else st(await r.text(),false);};
ov0.onmousedown=ev=>{if(scene&&doc){const b=sceneHit(ev);if(b){sel={layer:b.layer,key:liveRecord(b.layer,curFrame())};renderLayers();renderTimeline();renderProps();drawOverlay();}return;}
  if(scene||!doc)return;const g=geom();const r=ov0.getBoundingClientRect();const x=(ev.clientX-r.left)/g.sx,y=(ev.clientY-r.top)/g.sy;
  const f=curFrame();
  const selBox=boxes.find(b=>b.layer===sel.layer);
  if(selBox){for(let i=0;i<4;i++){if(Math.abs(selBox.xy[i*2]-x)*g.sx<6&&Math.abs(selBox.xy[i*2+1]-y)*g.sy<6){
      const k=activeKf(doc.layers[sel.layer],f);if(!k)return;snap();sel.key=kfs(doc.layers[sel.layer]).indexOf(k);
      const cx=k.pos[0],cy=k.pos[1];dragBox={mode:"scale",k,cx,cy,d0:Math.hypot(x-cx,y-cy)||1,q0:k.quad.slice()};return;}}}
  const order=boxes.slice().sort((a,b)=>(a.layer===sel.layer)-(b.layer===sel.layer));
  for(let i=order.length-1;i>=0;i--){const b=order[i];if(inQuad(b,x,y)){if(sel.layer!==b.layer){sel={layer:b.layer,key:-1};renderLayers();}
      const L=doc.layers[b.layer];const a=activeKf(L,f);if(!a)return;snap();sel.key=kfs(L).indexOf(a);
      const ks=ev.shiftKey?kfs(L):[a];renderTimeline();renderProps();drawOverlay();
      dragBox={mode:"move",L,ks,x0:x,y0:y,p0:ks.map(k=>k.pos.slice())};return;}}};
window.addEventListener("mousemove",ev=>{if(!dragBox)return;const g=geom();const r=ov0.getBoundingClientRect();const x=(ev.clientX-r.left)/g.sx,y=(ev.clientY-r.top)/g.sy;
  const L=doc.layers[sel.layer];
  if(dragBox.mode==="move"){const dx=Math.round(x-dragBox.x0),dy=Math.round(y-dragBox.y0);
    dragBox.ks.forEach((k,i)=>{k.pos=[dragBox.p0[i][0]+dx,dragBox.p0[i][1]+dy];});
    /* the boxes follow the drag here rather than being asked for again */
    if(!dragBox.b0)dragBox.b0=boxes.map(b=>b.xy.slice());
    boxes.forEach((b,i)=>{if(b.layer===sel.layer)b.xy=dragBox.b0[i].map((v,j)=>j%2?v+dy:v+dx);});}
  else{const f=(Math.hypot(x-dragBox.cx,y-dragBox.cy)||1)/dragBox.d0;dragBox.k.quad=dragBox.q0.map(v=>Math.round(v*f));
    if(!dragBox.b0)dragBox.b0=boxes.map(b=>b.xy.slice());
    boxes.forEach((b,i)=>{if(b.layer===sel.layer){const cx=(b.xy[0]+b.xy[4])/2,cy=(b.xy[1]+b.xy[5])/2;
      b.xy=dragBox.b0[i].map((v,j)=>{const c=j%2?cy:cx;return c+(v-c)*f;});}});}
  dirty=true;docSent=false;schedulePreview();drawOverlay();});
window.addEventListener("mouseup",()=>{if(!dragBox)return;dragBox=null;renderProps();schedulePreview();saveDraft();});
ov0.onwheel=ev=>{if(scene||!doc)return;const L=doc.layers[sel.layer]||{keys:[]};const k=activeKf(L,curFrame());if(!k)return;
  ev.preventDefault();mutate(()=>{k.rotation=(((k.rotation||0)+(ev.deltaY>0?16:-16))%1024+1024)%1024;retween(L);sel.key=kfs(L).indexOf(k);});};
/* DROP A PICTURE: it becomes an .abm beside the theme's clip and a texture of
   the selected layer - with a keyframe at the current frame if the layer had none. */
const pv0=document.getElementById("preview");
pv0.ondragover=ev=>{ev.preventDefault();pv0.classList.add("drop");};
pv0.ondragleave=()=>pv0.classList.remove("drop");
pv0.ondrop=async ev=>{ev.preventDefault();pv0.classList.remove("drop");if(scene||!doc)return;
  const files=await filesOfDT(ev.dataTransfer);
  for(const [fname,file] of files){
    if(sel.layer===0){
      /* layer 0 is the clear colour: art dropped there is never drawn, and
         its colour fills the screen - which looks like everything vanished */
      if(!confirm("Layer 0 is the clip's CLEAR COLOUR - the engine fills the screen with it and draws no picture from it.\n\nOK: put this on a new layer on top.\nCancel: stop."))
        {st("nothing dropped: pick a layer other than 0",false);return;}
      mutate(()=>{doc.layers.push({textures:[],keys:[]});sel={layer:doc.layers.length-1,key:-1};});}
    const L=doc.layers[sel.layer]||{textures:[],keys:[]};
    const k0=activeKf(L,curFrame());
    /* THE LAYER MAY BE A FLIPBOOK. Title.str's layers cycle 150 cells
       (anim_type 3), so one more texture on the end is never seen - ask
       whether the drop REPLACES the cells instead of joining them. */
    const cycles=L.textures.length>1&&k0&&k0.anim_type&&k0.anim_type!==0;
    let replace=cycles?confirm("Layer "+sel.layer+" flips through "+L.textures.length+" cells.\n\n"+
      "OK: replace them with what you are dropping.\nCancel: add it as one more cell."):false;
    /* black is the transparency on an additive layer (blend 2/1, 2/2), so a
       picture on white shows as a white box unless the white goes */
    /* BLACK IS THE TRANSPARENCY either way - the game colour-keys black on a
       24-bit texture, and an additive layer adds it as nothing - so a picture
       that came on white (a GIF from the web) shows as a white box. */
    let bg="";
    const additive=k0&&k0.src_blend===2&&(k0.dst_blend===1||k0.dst_blend===2);
    if((additive||!k0)&&confirm((additive?"This layer draws ADDITIVELY: black is transparent."
        :"The game treats BLACK as transparent on a picture like this.")+
        "\n\nRemove a white background from what you are dropping?"))bg="&bg=white";
    st("reading "+fname+"...");
    const r=await fetch("/asset?name="+encodeURIComponent(fname)+bg,{method:"POST",body:await file.arrayBuffer()});
    if(!r.ok){st("drop: "+await r.text(),false);continue;}
    const j=await r.json();
    mutate(()=>{const L=doc.layers[sel.layer];
      const start=replace?0:L.textures.length;
      if(replace)L.textures=j.names.slice();else L.textures=L.textures.concat(j.names);
      const hw=j.w/2,hh=j.h/2;
      /* THE CELL CYCLING LIVES ON THE DELTA KEY (ez2/strplay.c: the
         frametype-1 key is what the player steps every tick; the keyframe
         only sets the state), so both are written or the layer stands still. */
      const setAnim=(k,d)=>{const t=j.frames>1?3:(replace?0:k.anim_type||0);
        const sp=j.frames>1?j.cells_per_tick:(t?k.anim_delta:"inf");
        k.anim_type=t;k.anim_delta=sp;d.anim_type=t;d.anim_delta=j.frames>1?j.cells_per_tick:d.anim_delta;};
      if(!kfs(L).length){const f=curFrame();
        const k={framenum:f,frametype:0,pos:[320,240],uv0:[0,0,1,1],uv1:[0,0,1,1],quad:[-hw,hw,hw,-hw,-hh,-hh,hh,hh],texture_id:start,anim_type:0,anim_delta:"inf",rotation:0,color:[255,255,255,255],src_blend:5,dst_blend:6,stage_mode:0};
        const d=zeroDelta(f);setAnim(k,d);L.keys.push(k,d);sel.key=0;}
      else{const k=activeKf(L,curFrame());
        if(k){k.texture_id=start;setAnim(k,deltaOf(L,k));}}});
    st(j.frames>1?("added "+j.frames+" cells ("+j.how+") to layer "+sel.layer+" at "+j.cells_per_tick+" cells a tick")
                 :("added "+j.name+" ("+j.w+"x"+j.h+") to layer "+sel.layer));}
  fetch("/textures").then(r=>r.json()).then(j=>{window.texlist=j;renderProps();});};
/* a drop may be several files or a folder (the picker page's walker) */
async function filesOfDT(dt){
  const items=dt.items?[...dt.items]:[];const out=[];
  const walk=(entry,prefix)=>new Promise(res=>{
    if(entry.isFile)entry.file(f=>{out.push([prefix+f.name,f]);res();},()=>res());
    else if(entry.isDirectory){const rd=entry.createReader();const all=[];
      const step=()=>rd.readEntries(async es=>{if(!es.length){await Promise.all(all.map(e=>walk(e,prefix+entry.name+"/")));res();return;}all.push(...es);step();},()=>res());step();}
    else res();});
  const entries=items.map(i=>i.webkitGetAsEntry&&i.webkitGetAsEntry()).filter(Boolean);
  if(entries.length){await Promise.all(entries.map(e=>walk(e,"")));if(out.length)return out.sort((a,b)=>a[0].localeCompare(b[0],undefined,{numeric:true}));}
  return [...dt.files].map(f=>[f.name,f]);}
/* keys: arrows step the frame (shift: 10), space plays, ctrl+z/y undo/redo, delete removes the key */
window.addEventListener("keydown",ev=>{if(["INPUT","SELECT","TEXTAREA"].includes(document.activeElement.tagName))return;const fr=document.getElementById("frame");
  if(ev.key==="ArrowRight"||ev.key==="ArrowLeft"){fr.value=Math.max(0,Math.min(+fr.max,+fr.value+(ev.key==="ArrowRight"?1:-1)*(ev.shiftKey?10:1)));onFrame();ev.preventDefault();}
  else if(ev.key===" "){toggle();ev.preventDefault();}
  else if((ev.ctrlKey||ev.metaKey)&&ev.key.toLowerCase()==="z"){ev.shiftKey?redo():undo();ev.preventDefault();}
  else if((ev.ctrlKey||ev.metaKey)&&ev.key.toLowerCase()==="y"){redo();ev.preventDefault();}
  else if((ev.ctrlKey||ev.metaKey)&&ev.key.toLowerCase()==="c"&&!scene){copyKey();ev.preventDefault();}
  else if((ev.ctrlKey||ev.metaKey)&&ev.key.toLowerCase()==="v"&&!scene){pasteKey();ev.preventDefault();}
  else if(ev.key==="Delete"&&!scene){const ks=multi.size?[...multi]:[selKey()].filter(Boolean);if(ks.length)mutate(()=>{
    ks.forEach(k=>{const L=doc.layers[keyLayer(k)];if(!L)return;const d=deltaOf(L,k);L.keys=L.keys.filter(x=>x!==k&&x!==d);retween(L);});sel.key=-1;multi.clear();});}});
/* COPY / PASTE A KEYFRAME, its delta with it, across layers and clips: kept
   in localStorage with the texture's NAME, so a paste into another layer or
   another clip finds (or adds) that texture there. */
function copyKey(){const k=selKey();if(!k)return;const L=doc.layers[sel.layer];const d=deltaOf(L,k);
  const clean=o=>JSON.parse(JSON.stringify(o,(kk,v)=>kk==="_tween"?undefined:v));
  const item={key:clean(k),delta:clean(d),tween:!!k._tween,texture:L.textures[k.texture_id]||null};
  try{localStorage.setItem("clipedit.key",JSON.stringify(item));st("copied the keyframe at "+k.framenum+" (layer "+sel.layer+")");}catch(e){st("cannot copy: "+e,false);}}
function pasteKey(){let item=null;try{item=JSON.parse(localStorage.getItem("clipedit.key")||"null");}catch(e){}
  if(!item){st("nothing copied",false);return;}const L=doc.layers[sel.layer];if(!L)return;const f=curFrame();
  mutate(()=>{const old=kfs(L).find(k=>(k.framenum||0)===f);if(old){const od=deltaOf(L,old);L.keys=L.keys.filter(x=>x!==old&&x!==od);}
    const k=JSON.parse(JSON.stringify(item.key)),d=JSON.parse(JSON.stringify(item.delta));k.framenum=f;d.framenum=f;k._tween=item.tween;
    if(item.texture!==null){let ti=L.textures.findIndex(t=>t.toLowerCase()===item.texture.toLowerCase());if(ti<0){L.textures.push(item.texture);ti=L.textures.length-1;}
      k.texture_id=ti;}
    L.keys.push(k,d);sortKeys(L);retween(L);sel.key=kfs(L).indexOf(k);});
  st("pasted at frame "+f+" (layer "+sel.layer+")");}
/* EASE: the segment from the selected keyframe to the next becomes N linear
   pieces on an ease-in-out curve (the format tweens linearly per frame). */
function easeToNext(n){const L=doc.layers[sel.layer];const K=kfs(L);const a=selKey();const i=K.indexOf(a);const b=K[i+1];
  if(!a||!b){st("ease needs a next keyframe",false);return;}const f0=a.framenum||0,f1=b.framenum||0;n=Math.max(2,Math.min(n,f1-f0));
  const ease=t=>t<0.5?2*t*t:1-Math.pow(-2*t+2,2)/2;
  const mix=(x,y,t)=>x+(y-x)*t;
  mutate(()=>{a._tween=true;
    for(let s2=1;s2<n;s2++){const t=s2/n,e=ease(t),f=Math.round(f0+(f1-f0)*t);if(kfs(L).some(k=>(k.framenum||0)===f))continue;
      const k=JSON.parse(JSON.stringify(a));delete k._tween;k.framenum=f;k._tween=true;
      k.pos=a.pos.map((v,j)=>Math.round(mix(v,b.pos[j],e)));k.quad=a.quad.map((v,j)=>Math.round(mix(v,b.quad[j],e)));
      k.color=a.color.map((v,j)=>Math.round(mix(v,b.color[j],e)));k.rotation=Math.round(mix(a.rotation||0,b.rotation||0,e));
      k.uv0=a.uv0.map((v,j)=>mix(v,b.uv0[j],e));
      const d=zeroDelta(f);const ad=deltaOf(L,a);d.anim_type=ad.anim_type;d.anim_delta=ad.anim_delta;L.keys.push(k,d);}
    sortKeys(L);retween(L);sel.key=kfs(L).indexOf(a);});
  st("eased frames "+f0+".."+f1+" in "+n+" pieces");}
window.addEventListener("resize",drawOverlay);
async function save(){if(!scene)doc.layers.forEach(L=>{sortKeys(L);retween(L);});const r=await fetch("/save",{method:"POST",body:stripped()});const t=await r.text();st(t,r.ok);if(r.ok){dirty=false;clearDraft();}}
async function exportStr(){const r=await fetch("/export",{method:"POST"});st(await r.text(),r.ok);}
let playT0=0, playF0=0;
function toggle(){playing=!playing;document.getElementById("playB").textContent=playing?"Stop":"Play";
  if(playing){playT0=performance.now();playF0=curFrame();tick();}else{renderProps();docSent=docSent;schedulePreview();}}
/* paced by the wall clock, on a timer rather than requestAnimationFrame so a
   background tab keeps playing; a slow frame is skipped, never queued */
function tick(){if(!playing)return;const fr=document.getElementById("frame");const fps=scene?60:(doc.fps||60);
  let v=playF0+Math.floor((performance.now()-playT0)/1000*fps);const max=+fr.max;
  if(v>max){if(document.getElementById("loopP").checked){playT0=performance.now();playF0=0;v=0;}else{v=max;playing=false;document.getElementById("playB").textContent="Play";}}
  if(v!==+fr.value){fr.value=v;onFrame();}
  if(playing)setTimeout(tick,Math.max(4,500/fps));}
fetch("/textures").then(r=>r.json()).then(j=>{window.texlist=j;}).then(load);
/* notify(), busy() and the "ended" banner come from /ui.js */
/* SHOW ME IN THE GAME (EDITOR-ROADMAP.md 9): the screens that use this clip,
   each with its composer (the picture, original beside theme) and a launch */
fetch("/clip").then(r=>r.json()).then(c=>c.path&&fetch("/screen/of?path="+encodeURIComponent(c.path))).then(r=>r&&r.json()).then(l=>{
  const el=document.getElementById("onscreens");if(!l||!l.length)return;el.append("on: ");
  l.forEach(s=>{const a=document.createElement("a");a.href="/screen?screen="+s.name;a.textContent=s.label;a.title="the screen composer: this screen's picture, with and without the theme";a.style.color="#9cf";el.append(a," ");
    const b=document.createElement("button");b.textContent="launch";b.title="ez2play in a window on "+s.label+", with the theme - a saved clip reloads in it live";
    b.onclick=async()=>{const r=await fetch("/screen/launch?screen="+s.name,{method:"POST"});document.getElementById("status").textContent=await r.text();};el.append(b," ");});}).catch(()=>{});
window.onbeforeunload=()=>dirty?"unsaved edits":null;
</script></body></html>
"""


PICKER = r"""<!doctype html>
<html><head><meta charset="utf-8"><title>clipedit - the game</title>
<style>
 body{margin:0;font:13px system-ui,sans-serif;background:#1b1d22;color:#ddd;display:grid;grid-template-rows:auto auto 1fr;grid-template-columns:1fr 660px;height:100vh}
 #bar{grid-column:1/3;padding:8px 12px;background:#262a33;display:flex;gap:10px;align-items:center}
 #bar input{flex:1;background:#111;color:#eee;border:1px solid #444;padding:6px 8px;font-size:14px}
 #info{grid-column:1/3;color:#9ab;padding:4px 12px 6px;font-size:12px}
 #tree{overflow:auto;padding:4px 8px}
 #side{overflow:auto;border-left:1px solid #333;padding:8px;display:flex;flex-direction:column;gap:6px}
 #side img{max-width:640px;image-rendering:pixelated;background:#000}
 .n{display:flex;align-items:center;gap:6px;padding:2px 4px;border-radius:3px;white-space:nowrap}
 .n:hover{background:#2a3446}
 .n .car{width:14px;color:#889;cursor:pointer;text-align:center;user-select:none}
 .n .th{width:48px;height:36px;object-fit:contain;background:#000;border:1px solid #333;flex:none}
 .n .nm{cursor:pointer}
 .n.clip .nm:hover,.n.screen .nm:hover{text-decoration:underline}
 .b{font-size:10px;padding:0 5px;border-radius:8px;background:#3a4152;color:#cde}
 .b.theme{background:#6a5a1a;color:#fe8}.b.trace{background:#1a5a3a;color:#8fc}.b.missing{background:#5a1a1a;color:#f88}
 .kids{margin-left:20px;border-left:1px solid #2a2f3a;padding-left:4px}
 .crumb{color:#778;font-size:11px}
 .screen>.nm{font-weight:bold;color:#cde}
 button{background:#3a4152;color:#eee;border:1px solid #555;border-radius:3px;padding:4px 10px;cursor:pointer}
 button.act{padding:0 6px;font-size:11px;opacity:.55}
 .n:hover button.act{opacity:1}
 .n.drop{outline:2px dashed #fc6}
</style><script src="/ui.js"></script></head><body>
<div id="bar"><b>the game</b><input id="q" placeholder="filter - e.g. title, insertcoin, 5keymix combo" autofocus><span id="n"></span><a href="/text" title="the native-text plates: a theme restyles their font, colour and placement"><button>text</button></a><a href="/themes" title="the themes: what this one changes, its card, export / import, which one the editor writes into"><button>themes</button></a><button onclick="pickFile('')" title="import a zip (or a folder) whose files are named by their game path - an export, painted">import zip</button><button onclick="rebuild()" title="re-read the manifests, the tree and the theme">rebuild</button></div>
<div id="info"><span id="where"></span> - screens in play order; under a screen its manifest's roles, under a clip its textures; <span class="b theme">theme</span> = the theme holds its own copy, <span class="b trace">trace</span> = seen in a recorded run only. Click a clip to edit it, a texture to see it.</div>
<div id="tree"></div>
<div id="side"><div style="color:#9ab">preview</div><img id="big"><div id="bigname" class="crumb"></div></div>
<script>
let tree=null;
const q=document.getElementById("q"),el=document.getElementById("tree");
const io=new IntersectionObserver(es=>{es.forEach(e=>{if(e.isIntersecting){const im=e.target;if(im.dataset.src&&!im.src){im.src=im.dataset.src;}io.unobserve(im);}});},{root:el,rootMargin:"200px"});
function row(n,depth){
  const d=document.createElement("div");d.className="n "+n.kind;
  const car=document.createElement("span");car.className="car";const has=(n.children&&n.children.length);car.textContent=has?"▸":"";d.appendChild(car);
  if(n.path&&(n.kind==="clip"||n.kind==="texture")){const im=document.createElement("img");im.className="th";im.dataset.src="/thumb?path="+encodeURIComponent(n.path);im.onerror=()=>{im.style.visibility="hidden";};io.observe(im);d.appendChild(im);}
  const nm=document.createElement("span");nm.className="nm";nm.textContent=n.name;d.appendChild(nm);
  if(n.theme){const b=document.createElement("span");b.className="b theme";b.textContent="theme";d.appendChild(b);}
  if(n.from==="trace"){const b=document.createElement("span");b.className="b trace";b.textContent="trace";d.appendChild(b);}
  if(n.missing){const b=document.createElement("span");b.className="b missing";b.textContent="missing";d.appendChild(b);}
  if(n.kind!=="screen"&&n.kind!=="group"&&n.kind!=="role"&&n.kind!=="mode"){const b=document.createElement("span");b.className="b";b.textContent=n.kind;d.appendChild(b);}
  if(n.path){const c=document.createElement("span");c.className="crumb";c.textContent=n.path;d.appendChild(c);}
  actions(n,d);
  const wrap=document.createElement("div");wrap.appendChild(d);let kids=null;
  const toggle=()=>{if(!has)return;if(kids){kids.remove();kids=null;car.textContent="▸";return;}kids=document.createElement("div");kids.className="kids";n.children.forEach(c=>kids.appendChild(row(c,depth+1)));wrap.appendChild(kids);car.textContent="▾";};
  car.onclick=toggle;
  nm.onclick=async()=>{if(n.kind==="clip"&&n.path){const r=await fetch("/open",{method:"POST",body:JSON.stringify({path:n.path})});if(r.ok)location.href="/";else notify(await r.text(),false);}
    else if(n.kind==="texture"&&n.path){show(n);}else toggle();};
  if(n.kind==="texture"||n.kind==="clip"){d.onmouseenter=()=>{if(n.path)show(n,true);};}
  return wrap;}
let screenOf={},plateSet=new Set();
fetch("/text/plates").then(r=>r.json()).then(l=>{l.forEach(p=>plateSet.add(p.norm));render();});
fetch("/screens").then(r=>r.json()).then(l=>{l.forEach(s=>{screenOf[s.manifest.replace(/\.ini$/,"")]=s.name;});});
function btn(d,label,title,fn){const b=document.createElement("button");b.className="act";b.textContent=label;b.title=title;b.onclick=e=>{e.stopPropagation();fn();};d.appendChild(b);return b;}
function texturesUnder(n){const out=[],clips=[];const walk=m=>{if(m.kind==="texture"&&m.path)(m.run||[m.path]).forEach(p=>out.push(p));if(m.kind==="clip"&&m.path&&/\.str$/i.test(m.path))clips.push(m.path);(m.children||[]).forEach(walk);};walk(n);return {paths:out,clips};}
async function zip(n){const body=texturesUnder(n);body.name=(n.name||"textures").split(/\s/)[0];
  status("exporting "+(body.paths.length+body.clips.length)+" items...");
  const done=busy("zipping "+(body.paths.length+body.clips.length)+" items");
  const r=await fetch("/download.zip",{method:"POST",body:JSON.stringify(body)});done();
  if(!r.ok){notify(await r.text(),false);return;}
  const a=document.createElement("a");a.href=URL.createObjectURL(await r.blob());a.download=body.name+".zip";a.click();status("");}
async function importTo(path,named,fit){
  if(!Array.isArray(named))named=[[named.name,named]];
  status("importing "+(named.length>1?named.length+" files":named[0][0])+"...");
  const done=busy("importing "+(named.length>1?named.length+" files":named[0][0]));
  let r=await sendFiles("/import?path="+encodeURIComponent(path||"")+(fit?"&fit="+fit:""),named);
  let t=await r.text();done();status("");
  const f=await askFit(t);if(f)return importTo(path,named,f);
  notify(t,r.ok);if(r.ok)rebuild();}
/* A PICTURE OF ANOTHER SIZE is refused; this is the offer to scale it. */
async function askFit(msg){
  if(!/Drop it again with fit|Drop again with fit/.test(msg))return null;
  const how=prompt(msg+"\n\nScale it how? contain (whole picture, padded), cover (fill and crop) or stretch - empty to cancel.","contain");
  return how&&["contain","cover","stretch"].includes(how.trim())?how.trim():null;}
function pickFile(path,accept){const i=document.createElement("input");i.type="file";i.accept=accept||ACCEPT_IMG;i.multiple=true;
  i.onchange=()=>{if(i.files.length)importTo(path,[...i.files]);};i.click();}
/* WHAT A DROP MAY BE (tools/editor/decode.py): any picture Pillow reads,
   the game's own .abm or a pack .dds, an SVG, a video's frame, a zip or a
   folder of any of those. The accept lists are hints, not the rule - the
   server decodes what actually arrives. */
const ACCEPT_IMG="image/*,.png,.jpg,.jpeg,.webp,.avif,.tif,.tiff,.tga,.psd,.bmp,.gif,.dds,.abm,.svg,.zip";
const ACCEPT_RUN=ACCEPT_IMG+",video/*,.mp4,.webm,.mkv,.mov,.avi,.wmv,.gif";
const ACCEPT_VID="video/*,.mp4,.webm,.mkv,.mov,.avi,.wmv,.gif,.zip,image/*";
const ACCEPT_SND="audio/*,.wav,.ogg,.mp3,.flac,.opus,.m4a,.aiff,video/*";
/* a drop may carry a FOLDER: walk it so "drop the frames folder" works */
async function filesOf(dt){
  const out=[];const items=dt.items?[...dt.items]:[];
  const walk=(entry,prefix)=>new Promise(res=>{
    if(entry.isFile)entry.file(f=>{out.push([prefix+f.name,f]);res();},()=>res());
    else if(entry.isDirectory){const rd=entry.createReader();const all=[];
      const step=()=>rd.readEntries(async es=>{if(!es.length){await Promise.all(all.map(e=>walk(e,prefix+entry.name+"/")));res();return;}all.push(...es);step();},()=>res());step();}
    else res();});
  const entries=items.map(i=>i.webkitGetAsEntry&&i.webkitGetAsEntry()).filter(Boolean);
  if(entries.length){await Promise.all(entries.map(e=>walk(e,"")));if(out.length)return out;}
  return [...dt.files].map(f=>[f.name,f]);}
/* one file goes as the raw body (what every route took before); several go
   as multipart, names kept - a folder's names are its game paths */
async function sendFiles(url,named){
  if(named.length===1)return fetch(url+"&name="+encodeURIComponent(named[0][0]),{method:"POST",body:await named[0][1].arrayBuffer()});
  const fd=new FormData();named.forEach(([n,f])=>fd.append("f",f,n));
  return fetch(url,{method:"POST",body:fd});}
function pickRun(n,route,accept){const i=document.createElement("input");i.type="file";i.accept=accept;i.multiple=(route==="/import-run"||route==="/import-movie");
  i.onchange=()=>{if(i.files.length)sendRun(n,route,[...i.files].map(f=>[f.name,f]));};i.click();}
async function sendRun(n,route,named,fit){
  status("importing "+(named.length>1?named.length+" files":named[0][0])+" (a video takes a while)...");
  const key=(route==="/import-movie"||route==="/sound/import")?"path":"first";
  const url=route+"?"+key+"="+encodeURIComponent(n.path)+"&clip="+encodeURIComponent(n.clip||"")+(fit?"&fit="+fit:"");
  const done=busy((route==="/import-movie"?"encoding ":"importing ")+(named.length>1?named.length+" files":named[0][0]),
                  /\.(mp4|mov|mkv|webm|avi|wmv)$/i.test(named[0][0])?15:0);
  const r=await sendFiles(url,named);const t=await r.text();done();status("");
  const f=await askFit(t);if(f)return sendRun(n,route,named,f);
  notify(t,r.ok);if(r.ok)rebuild();}
function actions(n,d){
  if(n.kind==="screen"&&n.screen&&screenOf[n.screen])btn(d,"compose","edit this screen's layout on its picture",()=>{location.href="/screen?screen="+screenOf[n.screen];});
  if(n.kind==="screen"||n.kind==="mode"||(n.kind==="clip"&&/\.str$/i.test(n.path||""))||(n.kind==="group"&&n.from==="skin"))btn(d,"\u2913 zip","export every texture under this node as PNGs (a zip)",()=>zip(n));
  if(n.kind==="texture"&&n.path&&plateSet.has(n.path.toLowerCase().replace(/\\/g,"/").replace(/\.bmp$/,".abm")))
    btn(d,"text","this texture is a native-text plate: restyle its font, colour and placement",()=>{location.href="/text?path="+encodeURIComponent(n.path);});
  if(n.kind==="texture"&&n.path&&!n.run){
    btn(d,"\u2913","download this texture as PNG (the theme's copy when it has one)",()=>{location.href="/download?path="+encodeURIComponent(n.path)+(n.clip?"&clip="+encodeURIComponent(n.clip):"");});
    btn(d,"\u2912","replace it: any picture, an .abm or .dds, an SVG, a video frame - or a zip of them",()=>pickFile(n.path));
    d.ondragover=e=>{e.preventDefault();d.classList.add("drop");};d.ondragleave=()=>d.classList.remove("drop");
    d.ondrop=async e=>{e.preventDefault();d.classList.remove("drop");const fs=await filesOf(e.dataTransfer);if(fs.length)importTo(n.path,fs);};}
  if(n.kind==="texture"&&n.run){
    btn(d,"\u2912 frames","replace the "+n.run.length+" frames: a video, an animated GIF, a zip or a folder of pictures (resampled to "+n.run.length+")",()=>pickRun(n,"/import-run",ACCEPT_RUN));
    d.ondragover=e=>{e.preventDefault();d.classList.add("drop");};d.ondragleave=()=>d.classList.remove("drop");
    d.ondrop=async e=>{e.preventDefault();d.classList.remove("drop");const fs=await filesOf(e.dataTransfer);if(fs.length)sendRun(n,"/import-run",fs);};
    if(n.clip)btn(d,"\u2912 still","replace this flipbook with ONE picture (the clip's layers are rewritten in the theme)",()=>pickRun(n,"/still",ACCEPT_IMG));
    if(n.theme)btn(d,"\u21ba","reset: delete the theme's frames (and a still's clip rewrite)",async()=>{if(!confirm("delete the theme's "+n.run.length+" frames?"))return;
      const r=await fetch("/reset-run?first="+encodeURIComponent(n.path)+"&clip="+encodeURIComponent(n.clip||""),{method:"POST"});notify(await r.text(),r.ok);rebuild();});}
  if(n.kind==="sound"&&n.path){
    btn(d,"\u25b6","play it here (the theme's copy when it has one)",()=>{const a=new Audio("/sound?path="+encodeURIComponent(n.path)+"&t="+Date.now());a.play();});
    btn(d,"\u2913","download as WAV",()=>{location.href="/sound?download=1&path="+encodeURIComponent(n.path);});
    btn(d,"\u2912","replace with an audio file (WAV, or anything ffmpeg reads) - written into the theme as the game's 16-bit sound",()=>pickRun(n,"/sound/import",ACCEPT_SND));
    d.ondragover=e=>{e.preventDefault();d.classList.add("drop");};d.ondragleave=()=>d.classList.remove("drop");
    d.ondrop=async e=>{e.preventDefault();d.classList.remove("drop");const fs=await filesOf(e.dataTransfer);if(fs.length)sendRun(n,"/sound/import",fs);};
    if(n.theme)btn(d,"\u21ba","reset: delete the theme's copy",async()=>{const r=await fetch("/sound/reset?path="+encodeURIComponent(n.path),{method:"POST"});notify(await r.text(),r.ok);rebuild();});}
  if(n.kind==="movie"&&n.path){
    btn(d,"\u2912 video","replace this movie: a video in any format, or pictures to encode (it becomes <path>.mp4 in the theme)",()=>pickRun(n,"/import-movie",ACCEPT_VID));
    d.ondragover=e=>{e.preventDefault();d.classList.add("drop");};d.ondragleave=()=>d.classList.remove("drop");
    d.ondrop=async e=>{e.preventDefault();d.classList.remove("drop");const fs=await filesOf(e.dataTransfer);if(fs.length)sendRun(n,"/import-movie",fs);};
    btn(d,"\u21ba","reset: delete the theme's .mp4",async()=>{const r=await fetch("/reset-movie?path="+encodeURIComponent(n.path),{method:"POST"});notify(await r.text(),r.ok);rebuild();});}
  if(n.theme&&n.path&&n.kind==="texture"&&!n.run)btn(d,"\u21ba","reset: delete the theme's copy, back to the game's",async()=>{if(!confirm("delete the theme's copy of "+n.path+"?"))return;await fetch("/reset?path="+encodeURIComponent(n.path),{method:"POST"});rebuild();});
}
function status(t){document.getElementById("n").textContent=t;}
function show(n,hover){const big=document.getElementById("big");big.src="/thumb?big=1&path="+encodeURIComponent(n.path);document.getElementById("bigname").textContent=n.path+(n.run?"  ("+n.run.length+" frames, first shown)":"");}
function render(){el.innerHTML="";if(!tree)return;const t=q.value.toLowerCase().split(/\s+/).filter(Boolean);
  if(!t.length){tree.children.forEach(s=>el.appendChild(row(s,0)));document.getElementById("n").textContent="";return;}
  const hits=[];const walk=(n,crumbs)=>{const hay=(n.name+" "+(n.path||"")).toLowerCase();if(t.every(w=>hay.includes(w)))hits.push([n,crumbs]);(n.children||[]).forEach(c=>walk(c,crumbs.concat(n.name)));};
  tree.children.forEach(s=>walk(s,[]));document.getElementById("n").textContent=hits.length+" matches";
  hits.slice(0,300).forEach(([n,c])=>{const w=row(n,0);const cr=document.createElement("div");cr.className="crumb";cr.style.marginLeft="20px";cr.textContent=c.join("  ›  ");w.insertBefore(cr,w.firstChild);el.appendChild(w);});}
async function load(){el.textContent="reading the game's structure...";tree=await (await fetch("/tree")).json();render();}
async function rebuild(){const done=busy("reading the game's structure",1);el.textContent="rebuilding...";
  tree=await (await fetch("/tree?refresh=1")).json();done();render();}
q.oninput=render;load();
fetch("/theme").then(r=>r.json()).then(j=>{document.getElementById("where").textContent="theme: "+j.theme+"   game: "+j.root;});
/* notify(), busy() and the "ended" banner come from /ui.js */
</script></body></html>
"""


def extensions(h, state, method, u):
    """The pages of tools/editor: True when one of them answered."""
    from editor import flipbooks, screens, sounds, text, textures, themes
    for mod in (screens, textures, flipbooks, themes, text, sounds):
        if mod.handle(h, state, method, u):
            return True
    return False


def make_handler(state):
    class H(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"    # keep-alive: the page asks 60 times a second
        # headers and body leave as two small writes; with Nagle on, the
        # second waits for the client's delayed ACK - a flat 40 ms a frame
        disable_nagle_algorithm = True
        def log_message(self, *a):
            pass

        def send(self, code, body, ctype="text/plain; charset=utf-8", gz=False, headers=()):
            if isinstance(body, str):
                body = body.encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            for k, v in headers:
                self.send_header(k, v)
            if gz and "gzip" in (self.headers.get("Accept-Encoding") or ""):
                # a 1.2 MB frame is mostly black: zlib level 1 makes it a few
                # tens of KB in a couple of ms, and the browser inflates it
                # natively - far less to allocate and collect per frame
                body = gzip.compress(body, compresslevel=1)
                self.send_header("Content-Encoding", "gzip")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def body_json(self):
            n = int(self.headers.get("Content-Length", "0") or 0)
            return json.loads(self.rfile.read(n).decode("utf-8")) if n else None

        def do_GET(self):
            u = urllib.parse.urlparse(self.path)
            if u.path == "/":
                if state.rel is None or "pick" in u.query:
                    self.send(200, PICKER, "text/html; charset=utf-8")
                else:
                    self.send(200, PAGE, "text/html; charset=utf-8")
            elif u.path == "/ui.js":
                self.send(200, UI_JS, "application/javascript; charset=utf-8")
            elif u.path == "/ping":
                state.last_ping = time.time()
                self.send(200, "ok")
            elif u.path == "/stats":
                # the gaps between served previews over the last 1,200: a
                # freeze in playback is a long gap here
                t = state.times[-1200:]
                gaps = [(b - a) * 1000 for a, b in zip(t, t[1:])]
                self.send(200, json.dumps({"frames": len(t), "mean_ms": sum(gaps) / len(gaps) if gaps else 0,
                                           "max_ms": max(gaps) if gaps else 0,
                                           "over40": sum(1 for g in gaps if g > 40), "over100": sum(1 for g in gaps if g > 100)}),
                          "application/json")
                if "reset" in u.query:
                    state.times = []
            elif u.path == "/clips":
                self.send(200, json.dumps(state.clips()), "application/json")
            elif u.path == "/tree":
                with state.lock:
                    t = state.game_tree("refresh" in u.query)
                    tag = '"tree-%d"' % state.tree_gen
                if self.headers.get("If-None-Match") == tag and "refresh" not in u.query:
                    self.send_response(304)
                    self.send_header("ETag", tag)
                    self.send_header("Cache-Control", "no-cache")
                    self.end_headers()
                else:
                    self.send(200, json.dumps(t), "application/json", gz=True,
                              headers=[("ETag", tag), ("Cache-Control", "no-cache")])
            elif u.path == "/thumb":
                q = urllib.parse.parse_qs(u.query)
                with state.thumb_lock:          # never state.lock: see O1
                    png = state.thumb(q.get("path", [""])[0], "big" in q)
                if png is None:
                    self.send(404, "no thumbnail")
                else:
                    self.send_response(200)
                    self.send_header("Content-Type", "image/png")
                    self.send_header("Content-Length", str(len(png)))
                    self.send_header("Cache-Control", "max-age=3600")
                    self.end_headers()
                    self.wfile.write(png)
            elif u.path == "/theme":
                self.send(200, json.dumps({"theme": state.theme, "root": state.root}), "application/json")
            elif u.path == "/clip":
                self.send(200, json.dumps({"path": state.rel, "theme": state.theme, "json": state.doc}),
                          "application/json")
            elif u.path == "/textures":
                self.send(200, json.dumps(state.textures()), "application/json")
            elif not extensions(self, state, "GET", u):
                self.send(404, "not here")

        def do_POST(self):
            u = urllib.parse.urlparse(self.path)
            # the editor pages (tools/editor) run ez2play and ez2asset, never
            # the persistent renderer, so they do not hold state.lock
            if extensions(self, state, "POST", u):
                return
            with state.lock:
                if u.path == "/open":
                    err = state.open((self.body_json() or {}).get("path", ""))
                    self.send(400 if err else 200, err or "opened " + state.rel)
                elif u.path == "/save":
                    ok, msg = state.save(self.body_json())
                    self.send(200 if ok else 400, "saved %s%s" % (state.theme_json, ("\n" + msg) if msg else "")
                              if ok else "NOT saved as a valid clip: " + msg)
                elif u.path == "/export":
                    ok, msg = state.export()
                    self.send(200 if ok else 400, ("exported " if ok else "export failed: ") + msg)
                elif u.path == "/preview":
                    q = urllib.parse.parse_qs(u.query)
                    frame = int(q.get("frame", ["0"])[0])
                    # an empty body means "the doc you already hold": the page
                    # sends the clip only after an edit, not 60 times a second
                    doc = self.body_json()
                    if doc is None:
                        doc = state.doc
                    else:
                        state.doc = doc
                    img, err = state.preview(doc, frame)
                    if img is None:
                        self.send(500, err or "no image")
                    else:
                        state.times.append(time.time())
                        if len(state.times) > 5000:
                            del state.times[:2500]
                        # playing: a JPEG (a photographic frame gzips to half
                        # its size in 6 ms; it JPEGs to a twentieth in 2);
                        # paused or scrubbing: the exact BMP, gzipped when
                        # the browser takes it (a mostly black frame shrinks
                        # to a few tens of KB)
                        jpg = state.lossy(img) if "lossy" in q else None
                        if jpg is not None:
                            self.send(200, jpg, "image/jpeg")
                        else:
                            self.send(200, img, "image/bmp", gz=True)
                elif u.path == "/boxes":
                    q = urllib.parse.parse_qs(u.query)
                    frame = int(q.get("frame", ["0"])[0])
                    doc = self.body_json()
                    if doc is None:
                        doc = state.doc
                    self.send(200, json.dumps(state.boxes(doc, frame)), "application/json")
                elif u.path == "/asset":
                    q = urllib.parse.parse_qs(u.query)
                    n = int(self.headers.get("Content-Length", "0") or 0)
                    data = self.rfile.read(n)
                    info, err = state.add_asset(q.get("name", ["dropped.png"])[0], data,
                                                q.get("bg", [None])[0])
                    if info is None:
                        self.send(400, err)
                    else:
                        self.send(200, json.dumps(info), "application/json")
                else:
                    self.send(404, "not here")
    return H


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("clip", nargs="?", default=None,
                    help="the clip's GAME path, e.g. system\\title\\Common\\InsertCoin.str; none = a picker page")
    ap.add_argument("--root", default=os.environ.get("EZ2_ROOT"), help="the game data folder")
    ap.add_argument("--theme", required=True, help="the theme folder to write into")
    ap.add_argument("--exe", default=os.environ.get("EZ2_EXE"))
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--no-browser", action="store_true")
    ap.add_argument("--trace", default=os.environ.get("EZ2_TRACE_SCENES_FILE"),
                    help="a scene trace (EZ2_TRACE_SCENES=file run) whose openings the picker's tree adds per screen")
    ap.add_argument("--auto-exit", type=float, default=0, metavar="SECONDS",
                    help="quit when no page has pinged for this long (the desktop launcher's way to end)")
    a = ap.parse_args()
    if not a.root:
        sys.exit("clipedit: --root or EZ2_ROOT is needed")
    state = State(a)
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", a.port), make_handler(state))
    url = "http://127.0.0.1:%d/" % a.port
    print("clipedit: %s -> %s\n          %s" % (state.rel or "(picker)", state.theme_json if state.rel else state.theme, url))
    if not a.no_browser:
        threading.Timer(0.5, lambda: webbrowser.open(url)).start()
    if a.auto_exit > 0:
        # launched from a desktop entry there is nothing to close the server
        # from, so it ends itself once the browser tab has gone
        def watch():
            while True:
                time.sleep(2)
                if time.time() - state.last_ping > a.auto_exit:
                    print("clipedit: no page for %.0f s - exiting" % a.auto_exit)
                    srv.shutdown()
                    return
        threading.Thread(target=watch, daemon=True).start()
    # a SIGTERM (pkill, a session manager) ends it the way Ctrl+C does, so the
    # renderers are told to quit and the scratch folder goes
    import signal
    def on_term(signum, frame):
        threading.Thread(target=srv.shutdown, daemon=True).start()
    try:
        signal.signal(signal.SIGTERM, on_term)
    except (ValueError, AttributeError):
        pass
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        state.close()
        shutil.rmtree(state.scratch, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
