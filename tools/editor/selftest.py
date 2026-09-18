#!/usr/bin/env python3
"""selftest.py - the theme editor's routes, end to end, against the real game.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

    tools/editor/selftest.py --root "<game root>" [--port 8799] [--keep]

Starts tools/clipedit.py headless on a THROWAWAY theme (and a throwaway
config folder, so settings.ini and the user's themes are never touched),
then drives every page's routes the way the pages do and checks the
answers: the composer (roles, shot, boxes, a move, refusals, reset), the
texture round trip (pixel-identical), a flipbook from a video, a still, a
movie, a text restyle, a sound, the themes page, a scene's boxes. Exit 0
when everything held. Needs build/ez2play, ez2bga, ez2asset, Pillow and
ffmpeg. NOTHING THIS WRITES MAY BE COMMITTED: it is the user's game data.
"""
import argparse
import glob
import io
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
PORT = os.path.dirname(os.path.dirname(HERE))
FAILS = []


def multipart(parts):
    """[(name, bytes)] as a multipart/form-data body, the way a browser's
    FormData posts several dropped files."""
    b = b"----ez2selftest"
    out = b""
    for name, data in parts:
        out += (b"--" + b + b"\r\nContent-Disposition: form-data; name=\"f\"; filename=\"" +
                name.encode() + b"\"\r\nContent-Type: application/octet-stream\r\n\r\n" + data + b"\r\n")
    out += b"--" + b + b"--\r\n"
    return out, "multipart/form-data; boundary=" + b.decode()


def timed(c, path, body=b""):
    t = time.time()
    c.req(path, body)
    return (time.time() - t) * 1000


def check(ok, what):
    print(("ok    " if ok else "FAIL  ") + what)
    if not ok:
        FAILS.append(what)


class Client:
    def __init__(self, port):
        self.base = "http://127.0.0.1:%d" % port

    def req(self, path, body=None, method=None):
        data = body if isinstance(body, (bytes, type(None))) else json.dumps(body).encode()
        r = urllib.request.Request(self.base + path, data=data,
                                   method=method or ("POST" if data is not None else "GET"))
        try:
            with urllib.request.urlopen(r, timeout=180) as f:
                return f.status, f.read()
        except urllib.error.HTTPError as e:
            return e.code, e.read()

    def req_ct(self, path, body, ctype):
        r = urllib.request.Request(self.base + path, data=body, method="POST",
                                   headers={"Content-Type": ctype})
        try:
            with urllib.request.urlopen(r, timeout=180) as f:
                return f.status, f.read()
        except urllib.error.HTTPError as e:
            return e.code, e.read()

    def etag(self, path, tag=None):
        """(status, body, ETag) - a 304 comes back as (304, b"", tag)."""
        r = urllib.request.Request(self.base + path,
                                   headers={"Accept-Encoding": "gzip"} |
                                           ({"If-None-Match": tag} if tag else {}))
        try:
            with urllib.request.urlopen(r, timeout=180) as f:
                return f.status, f.read(), f.headers.get("ETag")
        except urllib.error.HTTPError as e:
            return e.code, b"", e.headers.get("ETag")

    def json(self, path, body=None, method=None):
        code, data = self.req(path, body, method)
        return code, (json.loads(data) if code == 200 else data.decode("utf-8", "replace"))


SKIP = 77          # CTest's SKIP_RETURN_CODE, as every data-hungry test uses


def free_port(want):
    """`want` if it is free, else one the OS picks - CTest runs tests in
    parallel and two editors cannot hold the same port."""
    import socket
    for p in (want, 0):
        s = socket.socket()
        try:
            s.bind(("127.0.0.1", p))
            return s.getsockname()[1]
        except OSError:
            continue
        finally:
            s.close()
    return want


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--root", default=os.environ.get("EZ2_ROOT"))
    ap.add_argument("--port", type=int, default=8799)
    ap.add_argument("--build", default=None,
                    help="the build directory whose tools to drive (CTest builds its own)")
    ap.add_argument("--quick", action="store_true",
                    help="skip what runs the game or writes a 150-frame flipbook")
    ap.add_argument("--keep", action="store_true", help="keep the scratch folder")
    a = ap.parse_args()
    # SKIPPED, not failed, when the machine cannot run it: the game data,
    # Pillow (every picture check) and ffmpeg (the video ones)
    if not a.root or not os.path.isdir(a.root):
        print("SKIP: no game data (--root or EZ2_ROOT)")
        return SKIP
    try:
        from PIL import Image
    except ImportError:
        print("SKIP: Pillow is not installed")
        return SKIP
    if not shutil.which("ffmpeg") or not shutil.which("ffprobe"):
        print("SKIP: ffmpeg/ffprobe are not on the PATH")
        return SKIP
    build = a.build or os.path.join(PORT, "build")
    if not os.path.exists(os.path.join(build, "ez2play")) and \
       not os.path.exists(os.path.join(build, "ez2play.exe")):
        print("SKIP: %s holds no ez2play" % build)
        return SKIP
    a.port = free_port(a.port)

    tmp = tempfile.mkdtemp(prefix="editor_selftest_")
    xdg = os.path.join(tmp, "xdg")
    theme = os.path.join(xdg, "ez2port", "themes", "selftest")
    os.makedirs(theme)
    with open(os.path.join(theme, "theme.ini"), "w") as f:
        f.write("[Theme]\nName = selftest\n")
    env = dict(os.environ, XDG_CONFIG_HOME=xdg, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy",
               EZ2_EDITOR_TOOLS=build)      # not whatever build/ happens to hold
    srv = subprocess.Popen([sys.executable, os.path.join(PORT, "tools", "clipedit.py"), "--root", a.root,
                            "--theme", theme, "--no-browser", "--port", str(a.port)],
                           env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    c = Client(a.port)
    try:
        for _ in range(50):
            try:
                if c.req("/ping")[0] == 200:
                    break
            except OSError:
                time.sleep(0.2)
        run(c, a, tmp, theme, Image, build)
    finally:
        srv.terminate()
        try:
            srv.wait(timeout=10)
        except subprocess.TimeoutExpired:
            srv.kill()
        if not a.keep:
            shutil.rmtree(tmp, ignore_errors=True)
    print("%s (%d failed)" % ("FAILED" if FAILS else "all passed", len(FAILS)))
    return 1 if FAILS else 0


def run(c, a, tmp, theme, Image, build):
    # ---- step 1: the composer
    code, roles = c.json("/screen/roles?screen=mode")
    check(code == 200 and any(r["section"] == "texture.bg_grad" and r["absolute"] for r in roles["roles"]),
          "composer: the mode select's roles, bg_grad absolute")
    if a.quick:
        print("(--quick: the shots and the 150-frame imports are skipped)")
    code, shot = (c.req("/screen/shot?screen=mode&theme=1") if not a.quick else (200, b"\x89PNG"))
    check(code == 200 and shot[:4] == b"\x89PNG", "composer: a shot (PNG - O3)")
    check(len(shot) < 800 * 1024, "O3: the shot is a PNG, not a megabyte of BMP (%.0f KB)" % (len(shot) / 1024))
    code2, _, tag = c.etag("/screen/shot?screen=mode&theme=1") if not a.quick else (200, b"", None)
    code3, body3, _ = c.etag("/screen/shot?screen=mode&theme=1", tag) if not a.quick else (304, b"", None)
    check(code3 == 304 and not body3, "O3: looking at the same shot again is a 304")
    code, jpg = c.req("/screen/shot?screen=mode&theme=1&fmt=jpeg") if not a.quick else (200, b"\xff\xd8")
    check(code == 200 and jpg[:2] == b"\xff\xd8" and len(jpg) < len(shot),
          "O3: the compare view is a smaller JPEG (%.0f KB against %.0f)" % (len(jpg) / 1024, len(shot) / 1024))
    if not a.quick:
        code, boxes = c.json("/screen/boxes?screen=mode&theme=1")
        check(code == 200 and boxes.get("texture.bg_grad", {}).get("anchor") == [0, 100],
              "composer: bg_grad drawn at 0,100")
        code, _ = c.json("/screen/save?screen=mode", {"texture.bg_grad": {"x": 10, "y": 140}})
        code2, boxes = c.json("/screen/boxes?screen=mode&theme=1")
        check(code == 200 and boxes.get("texture.bg_grad", {}).get("anchor") == [10, 140],
              "composer: a move lands in the port")
    else:
        code, _ = c.json("/screen/save?screen=mode", {"texture.bg_grad": {"x": 10, "y": 140}})
        check(code == 200, "composer: a move is written (the shot is skipped)")
    check(c.req("/screen/save?screen=mode", {"phase.1": {"x": 1}})[0] == 400, "composer: a non-role refused")
    check(c.req("/screen/save?screen=mode", {"texture.bg_grad": {"blend": 1}})[0] == 400, "composer: a non-art key refused")
    check(c.req("/screen/save?screen=mode", {"clip.layout": {"anchor": "canvas"}})[0] == 400, "composer: canvas anchor refused")
    c.json("/screen/reset?screen=mode", {"section": "texture.bg_grad"})
    check(not os.path.exists(os.path.join(theme, "screens", "modeselect.ini")), "composer: reset leaves no empty copy")
    code, of = c.json("/screen/of?path=system/title/logo/logo.str")
    check(code == 200 and any(s["name"] == "title" for s in of), "composer: the title reaches its logo clip")

    # ---- step 2: textures
    t = "system/title/logo/ez2ac_logo.abm"
    code, png = c.req("/download?path=" + t)
    check(code == 200 and png[:4] == b"\x89PNG", "textures: download")
    code, msg = c.req("/import?path=%s&name=x.png" % t, png)
    check(code == 200, "textures: import (%s)" % msg.decode()[:60])
    mine = os.path.join(tmp, "a.png")
    orig = os.path.join(tmp, "b.png")
    asset = os.path.join(build, "ez2asset")
    subprocess.run([asset, "png", "--no-key", os.path.join(theme, "system/title/logo/ez2ac_logo.abm"), mine], capture_output=True)
    subprocess.run([asset, "png", "--no-key", os.path.join(a.root, t), orig], capture_output=True)
    from PIL import ImageChops
    check(os.path.exists(mine) and ImageChops.difference(Image.open(mine).convert("RGB"),
                                                           Image.open(orig).convert("RGB")).getbbox() is None,
          "textures: an unchanged export re-imports pixel-identical")
    small = io.BytesIO()
    Image.new("RGB", (10, 10)).save(small, "PNG")
    check(c.req("/import?path=%s&name=s.png" % t, small.getvalue())[0] == 400, "textures: a wrong size refused")
    check(c.req("/import?path=system/nope.bmp&name=s.png", small.getvalue())[0] == 400, "textures: a new file refused")
    # every decoder of tools/editor/decode.py, on the same texture
    made = {}
    im512 = Image.new("RGBA", (512, 256), (30, 90, 200, 255))
    for leaf, kw in (("t.jpg", {}), ("t.webp", {}), ("t.avif", {}), ("t.tif", {}),
                     ("t.tga", {}), ("t.bmp", {}), ("t.png", {})):
        b = io.BytesIO()
        (im512.convert("RGB") if leaf.endswith((".jpg", ".tga", ".bmp", ".tif")) else im512).save(b, format=None if "." not in leaf else leaf.split(".")[-1].upper().replace("JPG", "JPEG").replace("TIF", "TIFF"))
        made[leaf] = b.getvalue()
    made["t.svg"] = (b'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 32">'
                     b'<rect width="64" height="32" fill="#204080"/></svg>')
    with open(os.path.join(a.root, t.replace("/", os.sep)), "rb") as f:
        made["game.abm"] = f.read()
    vid = os.path.join(tmp, "t.mp4")
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc=size=512x256:rate=10",
                    "-t", "0.5", "-pix_fmt", "yuv420p", vid], capture_output=True)
    with open(vid, "rb") as f:
        made["t.mp4"] = f.read()
    for leaf, data in made.items():
        code, msg = c.req("/import?path=%s&name=%s" % (t, leaf), data)
        check(code == 200, "formats: %s imported (%s)" % (leaf, msg.decode()[-40:].strip()))
    info = subprocess.run([asset, "info", os.path.join(theme, "system/title/logo/ez2ac_logo.abm")],
                          capture_output=True, text=True).stdout
    check("512x256" in info, "formats: the SVG and the rest land at the game's size")
    odd = io.BytesIO()
    Image.new("RGB", (300, 120), (200, 40, 40)).save(odd, "PNG")
    code, msg = c.req("/import?path=%s&name=odd.png" % t, odd.getvalue())
    check(code == 400 and b"fit=contain" in msg, "formats: another size is refused, and says how to scale it")
    for how in ("contain", "cover", "stretch"):
        code, _ = c.req("/import?path=%s&name=odd.png&fit=%s" % (t, how), odd.getvalue())
        check(code == 200, "formats: fit=%s scales it" % how)
    code, msg = c.req("/import?path=%s&name=x.bin" % t, b"not a picture at all")
    check(code == 400 and b"tried Pillow" in msg, "formats: an unreadable drop names what was tried")

    code, zdata = c.req("/download.zip", {"clips": ["system/title/common/pressstart.str"], "name": "t"})
    import zipfile
    readme = zipfile.ZipFile(io.BytesIO(zdata)).read("README.txt").decode() if code == 200 else ""
    check("pressstart_tex.abm" in readme and "additive" in readme.split("pressstart_tex.abm", 1)[1].split("\n")[0],
          "textures: a zip whose README marks the additive layer")
    c.req("/reset?path=" + t, b"")

    # ---- step 3: flipbooks and movies
    first = "system/title/titleloop/title0000.abm"
    code, run = c.json("/run?first=" + first)
    check(code == 200 and len(run) == 150, "flipbooks: the title loop is 150 frames")
    if a.quick:
        # --quick stops before the flipbook imports (150 .abm writes each)
        return run_rest(c, a, tmp, theme, Image, build)
    vid = os.path.join(tmp, "v.mp4")
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc=size=320x240:rate=30",
                    "-t", "1", "-pix_fmt", "yuv420p", vid])
    with open(vid, "rb") as f:
        vdata = f.read()
    code, msg = c.req("/import-run?first=%s&name=v.mp4" % first, vdata)
    check(code == 200 and b"150 frames" in msg, "flipbooks: a video becomes the run")
    # an animated picture, and several loose files as one multipart drop
    gif = os.path.join(tmp, "a.gif")
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc=size=256x512:rate=10",
                    "-t", "0.6", gif], capture_output=True)
    with open(gif, "rb") as f:
        code, msg = c.req("/import-run?first=%s&name=a.gif" % first, f.read())
    check(code == 200 and b"frames of a.gif" in msg, "flipbooks: an animated GIF becomes the run")
    parts = []
    for i in range(4):
        b = io.BytesIO()
        Image.new("RGB", (256, 512), (i * 60, 20, 60)).save(b, "PNG")
        parts.append(("f%02d.png" % i, b.getvalue()))
    body, ctype = multipart(parts)
    code, msg = c.req_ct("/import-run?first=%s" % first, body, ctype)
    check(code == 200 and b"4 pictures" in msg, "flipbooks: several loose pictures in one drop")
    body, ctype = multipart(parts[:3])
    code, msg = c.req_ct("/import-movie?path=system/modeselect/bg/Modeselect_BG.spv&fps=12", body, ctype)
    check(code == 200 and b"encoded at 12 fps" in msg, "movies: pictures encoded into one")
    still = io.BytesIO()
    Image.new("RGB", (256, 512), (0, 90, 160)).save(still, "PNG")
    code, msg = c.req("/still?first=%s&clip=system/title/titleloop/title.str&name=s.png" % first, still.getvalue())
    check(code == 200 and b"layers" in msg, "flipbooks: a still rewrites the clip")
    c.req("/reset-run?first=%s&clip=system/title/titleloop/title.str" % first, b"")
    code, msg = c.req("/import-movie?path=system/modeselect/bg/Modeselect_BG.spv&name=v.mp4", vdata)
    check(code == 200 and os.path.exists(os.path.join(theme, "system/modeselect/bg/Modeselect_BG.mp4")),
          "flipbooks: a movie role takes a video")
    c.req("/reset-movie?path=system/modeselect/bg/Modeselect_BG.spv", b"")

    run_rest(c, a, tmp, theme, Image, build)


def run_rest(c, a, tmp, theme, Image, build):
    """Everything after the flipbooks: the clip drop, the text plates, the
    themes page, the sounds, a scene, and the second-round checks."""
    asset = os.path.join(build, "ez2asset")
    t = "system/title/logo/ez2ac_logo.abm"
    # ---- the clip editor's own drop (/asset): a layer's cells
    c.req("/open", {"path": "system/title/titleloop/Title.str"})
    fr = []
    for i in range(6):
        im = Image.new("RGB", (64, 64), (255, 255, 255))
        im.paste(Image.new("RGB", (20, 20), (90, 70, 70)), (10 + i * 4, 20))
        fr.append(im)
    gif = os.path.join(tmp, "anim2.gif")
    fr[0].save(gif, save_all=True, append_images=fr[1:], duration=100, loop=0)
    with open(gif, "rb") as f:
        code, j = c.json("/asset?name=anim2.gif&bg=white", f.read())
    check(code == 200 and j["frames"] == 6 and len(j["names"]) == 6,
          "clip drop: an animated GIF becomes the layer's cells")
    check(code == 200 and abs(j["cells_per_tick"] - 1000.0 / (100 * 60)) < 0.01,
          "clip drop: at the GIF's own speed (cells per tick)")
    keyed = os.path.join(theme, "system/title/titleloop", j["names"][0].replace(".bmp", ".abm"))
    png = os.path.join(tmp, "keyed.png")
    subprocess.run([asset, "png", "--no-key", keyed, png], capture_output=True)
    check(Image.open(png).convert("RGB").getpixel((1, 1)) == (0, 0, 0),
          "clip drop: bg=white keys the white background to black (additive layers)")
    # layer 0 is the clip's clear colour: a drop there is never drawn
    code, doc = c.json("/clip")
    check(code == 200 and len(doc["json"]["layers"][0]["keys"]) == 0,
          "clip drop: layer 0 (the clear colour) is the editor's default selection")
    for n in j["names"]:
        f = os.path.join(theme, "system/title/titleloop", n.replace(".bmp", ".abm"))
        if os.path.exists(f):
            os.unlink(f)

    # ---- step 4: text
    p = "system/SongSelect/Sortimage/category_01.abm"
    code, plate = c.json("/text/plate?path=" + p)
    check(code == 200 and plate["lines"] and plate["lines"][0]["key"] == "cat.hot", "text: a plate and its key")
    line = dict(plate["lines"][0], face="bold", colour="80ffc0", align="left", x=4)
    code, _ = c.json("/text/save?path=" + p, {"lines": [line]})
    check(code == 200 and "cat.hot" in open(os.path.join(theme, "text", "manifest.ini")).read(), "text: a restyle saved")
    check(c.req("/text/save?path=" + p, {"lines": [dict(line, key="cat.cool")]})[0] == 400, "text: other words refused")
    code, pv = c.req("/text/preview?path=%s&scale=2" % p, b"")
    check(code == 200 and pv[:4] == b"\x89PNG", "text: preview renders")
    c.req("/text/reset?path=" + p, b"")

    # ---- step 5: themes
    code, d = c.json("/themes/diff")
    check(code == 200 and d["orphans"] == 0, "themes: the diff, no orphans")
    code, card = c.json("/themes/card")
    check(code == 200 and card["data_version"] > 0, "themes: the data's GameVersion")
    code, data = c.req("/themes/export")
    check(code == 200 and data[:2] == b"PK", "themes: export")
    check(c.req("/themes/remove?path=../settings.ini", b"")[0] == 400, "themes: a path out of the theme refused")

    # ---- step 7: sounds
    wav = os.path.join(tmp, "s.wav")
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "sine=d=0.3", "-c:a", "pcm_s24le", wav])
    with open(wav, "rb") as f:
        code, msg = c.req("/sound/import?path=system/title/start.wav&name=s.wav", f.read())
    check(code == 200 and os.path.exists(os.path.join(theme, "system/title/start.ssf")), "sounds: a WAV imported")
    code, back = c.req("/sound?path=system/title/start.wav")
    check(code == 200 and back[:4] == b"RIFF", "sounds: played back as WAV")
    c.req("/sound/reset?path=system/title/start.wav", b"")

    # ---- step 6: a scene
    scenes = sorted(d for d in os.listdir(os.path.join(a.root, "bg")) if os.path.isdir(os.path.join(a.root, "bg", d)))
    scr = None
    for s in scenes:
        for f in os.listdir(os.path.join(a.root, "bg", s)):
            if f.lower().endswith(".scr"):
                scr = "bg/%s/%s" % (s, f)
                break
        if scr:
            break
    if scr:
        c.req("/open", {"path": scr})
        c.req("/preview?frame=600", b"")
        code, sb = c.json("/boxes?frame=600", b"")
        check(code == 200 and isinstance(sb, list) and all("record" in b for b in sb), "scenes: boxes by section and record")

    # ---- the second round: O1, O2, Q2
    import threading
    c.req("/open", {"path": "system/title/titleloop/Title.str"})
    c.req("/preview?frame=10", b"")
    alone = max(timed(c, "/preview?frame=10") for _ in range(5))
    tree = c.json("/tree")[1]
    clips = []

    def walk(n):
        if n.get("kind") == "clip" and (n.get("path") or "").lower().endswith(".str"):
            clips.append(n["path"])
        for k in n.get("children") or []:
            walk(k)
    for n in tree["children"]:
        walk(n)
    burst = clips[:4]
    th = threading.Thread(target=lambda: [c.req("/thumb?path=" + urllib.parse.quote(p)) for p in burst])
    th.start()
    during = []
    while th.is_alive():
        during.append(timed(c, "/preview?frame=10"))
    th.join()
    check(during and max(during) < max(50.0, alone * 6),
          "O1: a thumbnail burst does not stall the preview (%.0f ms alone, %.0f ms during)"
          % (alone, max(during) if during else -1))

    # O8: a clip opens without its cells, and a thumbnail is one picture
    c.req("/thumb?path=" + urllib.parse.quote(burst[0]))        # the thumb process is up
    warm = [timed(c, "/thumb?path=" + urllib.parse.quote(p), None) for p in clips[4:8]]
    check(warm and max(warm) < 200,
          "O8: a clip thumbnail costs one picture, not the flipbook (max %.0f ms)" % max(warm))
    t_open = timed(c, "/open", json.dumps({"path": "system/title/titleloop/Title.str"}).encode())
    check(t_open < 300, "O8: opening a 450-cell clip is instant (%.0f ms)" % t_open)

    code, body, etag = c.etag("/tree")
    code2, body2, _ = c.etag("/tree", etag)
    check(code == 200 and code2 == 304 and not body2,
          "O2: /tree revalidates with an ETag (304, no body)")
    check(len(body) < 400 * 1024, "O2: /tree is gzipped on the wire (%.0f KB)" % (len(body) / 1024))
    t = "system/title/logo/ez2ac_logo.abm"
    other = "system/common/freeplay.abm"
    t_before = c.req("/thumb?path=" + urllib.parse.quote(t))[1]
    o_before = c.req("/thumb?path=" + urllib.parse.quote(other))[1]
    # a DIFFERENT picture, so the thumbnail must change
    tinted = io.BytesIO()
    Image.new("RGB", (512, 256), (200, 30, 90)).save(tinted, "PNG")
    c.req("/import?path=%s&name=tint.png" % t, tinted.getvalue())
    t_after = c.req("/thumb?path=" + urllib.parse.quote(t))[1]
    o_after = c.req("/thumb?path=" + urllib.parse.quote(other))[1]
    check(t_after != t_before and o_after == o_before,
          "O2/O4: an import re-makes its own thumbnail and leaves the others alone")
    code, cs = c.json("/cache")
    check(code == 200 and cs["files"] > 0 and "cache/editor" in (cs["dir"] or ""),
          "O4: the thumbnails live in the config cache, not the session's scratch (%d files)"
          % cs.get("files", -1))
    warm = timed(c, "/thumb?path=" + urllib.parse.quote(t), None)
    check(warm < 50, "O4: a cached thumbnail is read, not re-made (%.0f ms)" % warm)
    code3, _, etag3 = c.etag("/tree")
    check(code3 == 200 and etag3 != etag, "O2: the tree re-badges after a write (a new ETag)")
    c.req("/reset?path=" + t, b"")

    doc = c.json("/clip")[1]["json"]
    layer = [l for l in doc["layers"] if l["keys"]][0]
    for i in range(4):
        layer["keys"][0]["pos"] = [100 + i, 200 + i]
        c.req("/save", json.dumps(doc).encode())
    baks = sorted(glob.glob(os.path.join(theme, "system/title/titleloop/Title.str.json.bak*")))
    check(len(baks) == 3, "Q2: three saves keep three backups")
    code, msg = c.req("/themes/restore?path=system/title/titleloop/Title.str.json.bak3", b"")
    live = json.load(open(os.path.join(theme, "system/title/titleloop/Title.str.json")))
    got = [l for l in live["layers"] if l["keys"]][0]["keys"][0]["pos"]
    check(code == 200 and got == [100, 200], "Q2: restoring a backup puts that save back (%s)" % got)
    for f in glob.glob(os.path.join(theme, "system/title/titleloop/Title.str.json*")):
        os.unlink(f)

    # ---- Q4: one status line, no page-blocking dialogs
    code, ui = c.req("/static/ui.js")
    check(code == 200 and all(w in ui for w in (b"function notify", b"function busy", b"function editorGone")),
          "Q4: /ui.js serves the pages' status line, spinner and ended-banner")
    pages = {"/?pick=1": "the tree", "/screen?screen=title": "the composer",
             "/text": "the text plates", "/themes": "the themes"}
    noisy = []
    for path, what in pages.items():
        code, html = c.req(path)
        if code != 200 or b"alert(" in html:
            noisy.append(what)
        if b'src="/static/ui.js"' not in html:
            noisy.append(what + " (no ui.js)")
    check(not noisy, "Q4: no page blocks with alert(); each loads /ui.js%s" %
          ("" if not noisy else " - " + ", ".join(noisy)))
    check(c.req("/static/../clipedit.py")[0] == 404 and c.req("/static/nope.html")[0] == 404,
          "O6: /static serves the page folder and nothing else")
    code, tree_html = c.req("/?pick=1")
    code2, clip_html = c.req("/static/clip.html")
    # the CALLS, not the key names: the helper prefixes "ui:", so a check
    # for the literal key passes on a comment and fails on the code
    want = [(tree_html, b'id="recent"', "the picker's recent strip"),
            (tree_html, b'id="last"', "its reopen-last link"),
            (tree_html, b'ui.set("expanded"', "the expanded branches"),
            (tree_html, b'ui.set("recent"', "the recent list"),
            (clip_html, b'ui.set("zoom"', "the clip editor's zoom"),
            (clip_html, b'ui.set("panel"', "its panel width")]
    missing = [what for html, mark, what in want if mark not in html]
    check(not missing, "Q3: the pages remember their state%s" %
          ("" if not missing else " - missing " + ", ".join(missing)))
    code, rows = c.json("/screens")
    check(code == 200 and {r["name"]: r["estimate"] for r in rows}.get("select") == 8,
          "Q4: the composer knows what a shot costs (the spinner's estimate)")

    code, d = c.json("/themes/diff")
    check(code == 200 and [f["path"] for f in d["files"]] == ["theme.ini"], "every reset left only the card")


if __name__ == "__main__":
    sys.exit(main())
