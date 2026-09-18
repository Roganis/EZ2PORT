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
from editor.common import find_tool, norm as common_norm, resolve_ci  # noqa: E402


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
        from editor import cache as _cache
        freed = _cache.trim()
        if freed:
            print("clipedit: cache trimmed by %.0f MB" % (freed / 1048576.0))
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
        """Nothing to delete since O4: a thumbnail is keyed on the mtime and
        size of the file that answered, so a changed file simply has a new
        key and the old entry ages out of the cache. Kept as the one place
        the writers call, and as the place to do it again if the keying ever
        stops carrying the source."""
        return 0

    def cache_state(self):
        """What the persistent cache holds, for the selftest and /stats."""
        from editor import cache as _cache
        r = _cache.root()
        out = {"dir": r, "files": 0, "bytes": 0}
        for dp, dn, fn in os.walk(r or ""):
            for n in fn:
                try:
                    out["bytes"] += os.path.getsize(os.path.join(dp, n))
                    out["files"] += 1
                except OSError:
                    pass
        return out

    def thumb(self, path, big=False):
        """A small PNG of a game path: a clip at a third of its length through
        a second serve renderer, a texture decoded by ez2asset. Kept in the
        config directory's cache, keyed on the file that answered, so it
        survives the editor ending (O4). None without Pillow."""
        try:
            from PIL import Image
        except ImportError:
            return None
        from editor import cache as _cache
        low = path.lower()
        src = resolve_ci(self.theme, path) if self.theme else None
        if src and low.endswith((".str", ".scr")) and not os.path.exists(src):
            src = src + ".json" if os.path.exists(src + ".json") else None
        if not src:
            src = resolve_ci(self.root, path)
        if not src:
            return None
        # a clip's picture is drawn from the textures BESIDE it, so a theme
        # file in its folder is part of what the thumbnail is of
        extra = (_cache.dir_stamp(os.path.join(self.theme, os.path.dirname(path)))
                 if low.endswith((".str", ".scr")) else None)
        ckey = _cache.key(common_norm(path), bool(big), _cache.stamp(src), extra)
        hit = _cache.get("thumbs", ckey, ".png")
        if hit is not None:
            return hit
        cache = os.path.join(self.scratch, "thumbs")
        os.makedirs(cache, exist_ok=True)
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
        buf = io.BytesIO()
        im.save(buf, "PNG", optimize=False)
        _cache.put("thumbs", ckey, ".png", buf.getvalue())
        return buf.getvalue()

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
                from editor import common as _c
                _c.send_page(self, "tree.html" if (state.rel is None or "pick" in u.query)
                             else "clip.html")
            elif u.path.startswith("/static/") or u.path == "/ui.js":
                from editor import common as _c
                leaf = "ui.js" if u.path == "/ui.js" else u.path[len("/static/"):]
                if "/" in leaf or "\\" in leaf or leaf.startswith("."):
                    self.send(404, "not here")      # the folder, nothing else
                else:
                    _c.send_page(self, leaf)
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
            elif u.path == "/cache":
                self.send(200, json.dumps(state.cache_state()), "application/json")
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
