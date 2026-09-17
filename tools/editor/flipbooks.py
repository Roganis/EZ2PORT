"""Flipbooks and video (EDITOR-ROADMAP.md step 3): the largest surfaces.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

A FLIPBOOK is a numbered run of textures a clip layer cycles through
(`title0000.abm .. title0149.abm` - video shipped as textures; the tree
collapses one into a node carrying `run`). A MOVIE is a `.spv` a screen
role or a song plays; a theme replaces it with an `.mp4` at the same game
path (ezPathHdVideo).

    POST /import-run?first=GAME&name=FILE   body: a zip of pictures, or a video
         the run's N frames written into the theme at the run's own paths;
         pictures are taken in name order, a video is decoded at the frames'
         size; either is resampled to N evenly when the count differs
    POST /still?first=GAME&clip=GAME&name=FILE   body: one picture
         "replace this flipbook with one picture": written at the run's
         first path, and the clip's layers that flip through the run are
         rewritten (in the theme's `<clip>.str.json`) to show that one cell
    POST /reset-run?first=GAME[&clip=GAME]   the theme's frames deleted (and
         the clip's .str.json when a still made it)
    POST /import-movie?path=GAME.spv&name=FILE   body: a video
         copied to <theme>/<path>.mp4, re-encoded to h264 yuv420p (no audio)
         unless it already is h264/mpeg4/vp8/vp9 in yuv420p - what the
         port's decoder is built with (thirdparty/fetch-ffmpeg.sh)
    POST /reset-movie?path=GAME.spv
"""
import io
import json
import os
import re
import shutil
import subprocess
import tempfile
import zipfile

from . import common, textures

RUN_RE = re.compile(r"^(.*?)(\d{2,5})(\.[a-z0-9]+)$", re.I)
PLAYABLE = {"h264", "mpeg4", "vp8", "vp9"}
VIDEO_EXT = (".mp4", ".m4v", ".mov", ".mkv", ".webm", ".avi", ".gif", ".wmv", ".asf", ".spv", ".ogv")


def run_of(state, first):
    """The game paths of the numbered run `first` starts (or belongs to), in order."""
    g = textures.game_file(state, first)
    if not g:
        return []
    d = os.path.dirname(g)
    m = RUN_RE.match(os.path.basename(g))
    if not m:
        return []
    pre, ext = m.group(1).lower(), m.group(3).lower()
    frames = []
    for f in os.listdir(d):
        mm = RUN_RE.match(f)
        if mm and mm.group(1).lower() == pre and mm.group(3).lower() == ext:
            frames.append((int(mm.group(2)), os.path.relpath(os.path.join(d, f), state.root).replace(os.sep, "/")))
    return [r for _, r in sorted(frames)]


def resample(items, n):
    if not items:
        return []
    if len(items) == n:
        return list(items)
    if n == 1:
        return [items[0]]
    return [items[round(i * (len(items) - 1) / (n - 1))] for i in range(n)]


def ffmpeg():
    return shutil.which("ffmpeg")


def probe(path):
    """(codec, pix_fmt) of the first video stream, or (None, None)."""
    fp = shutil.which("ffprobe")
    if not fp:
        return None, None
    r = subprocess.run([fp, "-v", "error", "-select_streams", "v:0", "-show_entries",
                        "stream=codec_name,pix_fmt", "-of", "json", path], capture_output=True, text=True)
    try:
        s = json.loads(r.stdout)["streams"][0]
        return s.get("codec_name"), s.get("pix_fmt")
    except (ValueError, KeyError, IndexError):
        return None, None


def video_frames(state, data, name, w, h):
    """[png bytes] of every frame of a video, scaled to w x h; or (None, error)."""
    ff = ffmpeg()
    if not ff:
        return None, "decoding a video needs ffmpeg on the PATH"
    tmp = tempfile.mkdtemp(dir=state.scratch)
    src = os.path.join(tmp, "in" + (os.path.splitext(name)[1] or ".mp4"))
    with open(src, "wb") as f:
        f.write(data)
    r = subprocess.run([ff, "-v", "error", "-i", src, "-vf",
                        "scale=%d:%d:flags=lanczos,format=rgba" % (w, h), "-an",
                        os.path.join(tmp, "f%06d.png")], capture_output=True, text=True)
    frames = sorted(f for f in os.listdir(tmp) if f.startswith("f") and f.endswith(".png"))
    out = []
    for f in frames:
        with open(os.path.join(tmp, f), "rb") as fh:
            out.append(fh.read())
    shutil.rmtree(tmp, ignore_errors=True)
    if not out:
        return None, "ffmpeg decoded no frames: %s" % r.stderr.strip()[-400:]
    return out, ""


def zip_pictures(data):
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        names = sorted((n for n in z.namelist()
                        if not n.startswith("__MACOSX") and not n.endswith("/")
                        and n.lower().endswith((".png", ".jpg", ".jpeg", ".bmp", ".webp", ".tga"))),
                       key=lambda n: [int(t) if t.isdigit() else t.lower() for t in re.split(r"(\d+)", n)])
        return [z.read(n) for n in names]


def import_run(state, first, name, data):
    run = run_of(state, first)
    if not run:
        return None, "%s is not a numbered run of the game" % first
    info = common.asset_info(state.asset, textures.game_file(state, run[0]))
    if not info:
        return None, "cannot read %s" % run[0]
    low = name.lower()
    if low.endswith(VIDEO_EXT):
        pics, err = video_frames(state, data, name, info[0], info[1])
        if pics is None:
            return None, err
        source = "%d video frames" % len(pics)
    elif low.endswith(".zip") or data[:4] == b"PK\x03\x04":
        pics = zip_pictures(data)
        source = "%d pictures" % len(pics)
    else:
        return None, "give a zip of numbered pictures or a video (%s)" % " ".join(VIDEO_EXT)
    if not pics:
        return None, "nothing to import"
    n_src = len(pics)
    pics = resample(pics, len(run))
    # every size checked before anything is written: no half-replaced run
    try:
        from PIL import Image
    except ImportError:
        return None, "importing pictures needs Pillow"
    ok = {(info[0], info[1]), (info[0] * 2, info[1] * 2)}
    for i, png in enumerate(pics):
        try:
            size = Image.open(io.BytesIO(png)).size
        except Exception as e:  # noqa: BLE001
            return None, "picture %d is not a picture: %s" % (i + 1, e)
        if size not in ok:
            return None, "picture %d is %dx%d; the run's frames are %dx%d (or %dx%d for a 2x copy) - nothing written" % (
                i + 1, size[0], size[1], info[0], info[1], info[0] * 2, info[1] * 2)
    errs = []
    for rel, png in zip(run, pics):
        m, e = textures.import_picture(state, rel, png)
        if e:
            errs.append(e)
            if len(errs) > 3:
                break
    if errs:
        return None, "stopped: " + "\n".join(errs)
    return "%s -> %d frames of %s%s" % (source, len(run), os.path.basename(run[0]),
                                       "" if n_src == len(run) else " (resampled)"), ""


def clip_json_path(state, clip):
    """<theme>/<the game's own spelling of the clip>.json (what clipedit writes)."""
    g = common.resolve_ci(state.root, clip)
    rel = os.path.relpath(g, state.root) if g else clip.replace("\\", "/")
    return os.path.join(state.theme, *rel.replace(os.sep, "/").split("/")) + ".json"


def load_clip(state, clip):
    tj = clip_json_path(state, clip)
    if os.path.exists(tj):
        with open(tj, encoding="utf-8") as f:
            return json.load(f)
    src = common.resolve_ci(state.theme, clip) or common.resolve_ci(state.root, clip)
    if not src:
        return None
    r = subprocess.run([state.asset, "to-json", src], capture_output=True, text=True)
    return json.loads(r.stdout) if r.returncode == 0 else None


def still(state, first, clip, data):
    run = run_of(state, first)
    if not run:
        return None, "%s is not a numbered run of the game" % first
    if not clip:
        return None, "which clip flips through this run? (clip=)"
    doc = load_clip(state, clip)
    if doc is None:
        return None, "cannot read the clip %s" % clip
    leaves = {os.path.basename(r).lower().rsplit(".", 1)[0] for r in run}
    layers = []
    for li, layer in enumerate(doc.get("layers", [])):
        names = [t.lower().rsplit(".", 1)[0] for t in layer.get("textures", [])]
        if names and sum(1 for n in names if n in leaves) > len(names) // 2:
            layers.append(li)
    if not layers:
        return None, "no layer of %s flips through %s" % (clip, os.path.basename(run[0]))
    m, e = textures.import_picture(state, run[0], data)
    if e:
        return None, e
    leaf = os.path.splitext(os.path.basename(run[0]))[0] + ".bmp"
    for li in layers:
        doc["layers"][li]["textures"] = [leaf]
        for k in doc["layers"][li]["keys"]:
            k["texture_id"] = 0
            k["anim_type"] = 0          # still: no cell cycling
    tj = clip_json_path(state, clip)
    os.makedirs(os.path.dirname(tj), exist_ok=True)
    with open(tj, "w", encoding="utf-8") as f:
        json.dump(doc, f, indent=1)
    chk = subprocess.run([state.asset, "from-json", tj, os.path.join(state.scratch, "still-check.str")],
                         capture_output=True, text=True)
    if chk.returncode != 0:
        os.unlink(tj)
        return None, "the rewritten clip does not parse: %s" % chk.stderr.strip()
    return "%s; %s layers %s now show that one picture" % (m, os.path.basename(clip), layers), ""


def reset_run(state, first, clip):
    gone = []
    for rel in run_of(state, first):
        gone += textures.reset(state, rel)
    if clip:
        tj = clip_json_path(state, clip)
        if os.path.exists(tj):
            doc = load_clip(state, clip)
            one = [l for l in doc.get("layers", []) if len(l.get("textures", [])) == 1
                   and l["textures"][0].lower().rsplit(".", 1)[0] == os.path.basename(first).lower().rsplit(".", 1)[0]]
            if one:
                os.unlink(tj)
                gone.append(os.path.relpath(tj, state.theme))
    return gone


def import_movie(state, path, name, data):
    if not path.lower().endswith(".spv"):
        return None, "a movie role's path ends in .spv (%s)" % path
    g = common.resolve_ci(state.root, path)
    if not g:
        return None, "%s is not a movie of the game" % path
    rel = os.path.relpath(g, state.root)
    dst = os.path.join(state.theme, rel[:-4] + ".mp4")
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    tmp = os.path.join(state.scratch, "movie-in" + (os.path.splitext(name)[1] or ".mp4"))
    with open(tmp, "wb") as f:
        f.write(data)
    codec, pix = probe(tmp)
    if codec in PLAYABLE and pix in ("yuv420p", "yuvj420p") and name.lower().endswith((".mp4", ".m4v", ".mov")):
        shutil.move(tmp, dst)
        how = "copied (%s %s)" % (codec, pix)
    else:
        ff = ffmpeg()
        if not ff:
            return None, "%s is %s/%s; re-encoding it needs ffmpeg on the PATH" % (name, codec, pix)
        r = subprocess.run([ff, "-v", "error", "-y", "-i", tmp, "-c:v", "libx264", "-preset", "medium",
                            "-crf", "18", "-pix_fmt", "yuv420p", "-an", dst], capture_output=True, text=True)
        os.unlink(tmp)
        if r.returncode != 0:
            return None, "ffmpeg failed: %s" % r.stderr.strip()[-400:]
        how = "re-encoded from %s/%s to h264 yuv420p" % (codec, pix)
    return "%s -> %s (%s)" % (path, os.path.relpath(dst, state.theme), how), ""


def handle(h, state, method, u):
    p = u.path
    if p not in ("/import-run", "/still", "/reset-run", "/import-movie", "/reset-movie", "/run"):
        return False
    q = common.query(h.path)
    if method == "GET" and p == "/run":
        common.send_json(h, run_of(state, q.get("first", "")))
        return True
    if method != "POST":
        h.send(404, "not here")
        return True
    n = int(h.headers.get("Content-Length", "0") or 0)
    data = h.rfile.read(n) if p in ("/import-run", "/still", "/import-movie") else b""
    if p == "/import-run":
        msg, err = import_run(state, q.get("first", ""), q.get("name", ""), data)
    elif p == "/still":
        msg, err = still(state, q.get("first", ""), q.get("clip", ""), data)
    elif p == "/reset-run":
        msg, err = "removed: " + ", ".join(reset_run(state, q.get("first", ""), q.get("clip", ""))), ""
    elif p == "/import-movie":
        msg, err = import_movie(state, q.get("path", ""), q.get("name", ""), data)
    else:
        g = common.resolve_ci(state.root, q.get("path", ""))
        f = os.path.join(state.theme, os.path.relpath(g, state.root)[:-4] + ".mp4") if g else None
        if f and os.path.exists(f):
            os.unlink(f)
            msg, err = "removed " + os.path.relpath(f, state.theme), ""
        else:
            msg, err = "nothing to remove", ""
    if msg:
        textures.invalidate(state)
    h.send(400 if err else 200, err or msg)
    return True
