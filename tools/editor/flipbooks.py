"""Flipbooks and video (EDITOR-ROADMAP.md step 3): the largest surfaces.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

A FLIPBOOK is a numbered run of textures a clip layer cycles through
(`title0000.abm .. title0149.abm` - video shipped as textures; the tree
collapses one into a node carrying `run`). A MOVIE is a `.spv` a screen
role or a song plays; a theme replaces it with an `.mp4` at the same game
path (ezPathHdVideo).

    POST /import-run?first=GAME&name=FILE[&fit=...]   body: one file, or a
         multipart of several (a folder the page walked). A zip, a video in
         any format ffprobe reads, an animated GIF / APNG / WebP, or loose
         pictures in name order - decode.py takes them all; the run's N
         frames are written at the run's own paths, resampled to N
    POST /still?first=GAME&clip=GAME&name=FILE   body: one picture
         "replace this flipbook with one picture": written at the run's
         first path, and the clip's layers that flip through the run are
         rewritten (in the theme's `<clip>.str.json`) to show that one cell
    POST /reset-run?first=GAME[&clip=GAME]   the theme's frames deleted (and
         the clip's .str.json when a still made it)
    POST /import-movie?path=GAME.spv&name=FILE[&fps=N]   body: a video in
         any format, or a run of pictures to encode at `fps` (60 default);
         it becomes <theme>/<path>.mp4, copied when it is already
         h264/mpeg4/vp8/vp9 in yuv420p - what the port's decoder is built
         with (thirdparty/fetch-ffmpeg.sh) - and re-encoded otherwise
    POST /reset-movie?path=GAME.spv
"""
import json
import os
import re
import shutil
import subprocess
import tempfile

from . import common, decode, textures

RUN_RE = re.compile(r"^(.*?)(\d{2,5})(\.[a-z0-9]+)$", re.I)
PLAYABLE = {"h264", "mpeg4", "vp8", "vp9"}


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


def import_run(state, first, files, fit=None):
    """The run's frames from what was dropped (decode.to_frames: a zip, a
    folder, several pictures, an animated picture, a video, or a mix),
    resampled to the run's length. Nothing is written until every frame is
    the right size."""
    run = run_of(state, first)
    if not run:
        return None, "%s is not a numbered run of the game" % first
    info = common.asset_info(state.asset, textures.game_file(state, run[0]))
    if not info:
        return None, "cannot read %s" % run[0]
    pics, how, err = decode.to_frames(state, files, (info[0], info[1]), fit)
    if pics is None:
        return None, err
    n_src = len(pics)
    pics = resample(pics, len(run))
    ok = {(info[0], info[1]), (info[0] * 2, info[1] * 2)}
    for i, im in enumerate(pics):
        if im.size not in ok:
            fitted = decode.fit_image(im, info[0], info[1], fit)
            if fitted is None:
                return None, ("frame %d is %dx%d; the run's frames are %dx%d - nothing written. "
                              "Drop again with fit=contain, cover or stretch to scale them."
                              % (i + 1, im.size[0], im.size[1], info[0], info[1]))
            pics[i] = fitted
    errs = []
    for rel, im in zip(run, pics):
        m, e = textures.import_picture(state, rel, decode.png_bytes(im), os.path.basename(rel), fit)
        if e:
            errs.append(e)
            if len(errs) > 3:
                break
    if errs:
        return None, "stopped: " + "\n".join(errs)
    return "%s -> %d frames of %s%s" % (how, len(run), os.path.basename(run[0]),
                                        "" if n_src == len(run) else " (%d resampled to %d)" % (n_src, len(run))), ""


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


def still(state, first, clip, data, name="", fit=None):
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
    m, e = textures.import_picture(state, run[0], data, name, fit)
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


def import_movie(state, path, files, fps=60):
    """Replace a `.spv` movie role with `<theme>/<path>.mp4`. Takes any
    video ffprobe reads - copied when it is already h264/mpeg4/vp8/vp9 in
    yuv420p (what thirdparty/fetch-ffmpeg.sh builds the decoder with),
    re-encoded otherwise - or a run of pictures (a zip, a folder, an
    animated GIF...), which is encoded at `fps`."""
    if not path.lower().endswith(".spv"):
        return None, "a movie role's path ends in .spv (%s)" % path
    g = common.resolve_ci(state.root, path)
    if not g:
        return None, "%s is not a movie of the game" % path
    rel = os.path.relpath(g, state.root)
    dst = os.path.join(state.theme, rel[:-4] + ".mp4")
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    tmp = tempfile.mkdtemp(dir=state.scratch)
    try:
        name, data = files[0]
        src = os.path.join(tmp, "in" + (os.path.splitext(name)[1].lower() or ".mp4"))
        with open(src, "wb") as f:
            f.write(data)
        video, codec, _native = decode.is_video(src)
        if len(files) == 1 and video:
            pix = probe_pix(src)
            if codec in PLAYABLE and pix in ("yuv420p", "yuvj420p") and name.lower().endswith((".mp4", ".m4v", ".mov")):
                shutil.move(src, dst)
                return "%s -> %s (copied, %s %s)" % (path, os.path.relpath(dst, state.theme), codec, pix), ""
            ff = decode.have("ffmpeg")
            if not ff:
                return None, "%s is %s/%s; re-encoding it needs ffmpeg on the PATH" % (name, codec, pix)
            r = subprocess.run([ff, "-v", "error", "-y", "-i", src, "-c:v", "libx264", "-preset", "medium",
                                "-crf", "18", "-pix_fmt", "yuv420p", "-an", dst], capture_output=True, text=True)
            if r.returncode != 0:
                return None, "ffmpeg failed: %s" % r.stderr.strip()[-400:]
            return "%s -> %s (re-encoded from %s/%s to h264 yuv420p)" % (
                path, os.path.relpath(dst, state.theme), codec, pix), ""
        # a run of pictures becomes the movie
        pics, how, err = decode.to_frames(state, files, None, None)
        if pics is None:
            return None, err
        ff = decode.have("ffmpeg")
        if not ff:
            return None, "making a movie out of pictures needs ffmpeg on the PATH"
        w, h = pics[0].size
        w, h = w - (w & 1), h - (h & 1)          # h264 wants even dimensions
        seq = os.path.join(tmp, "seq")
        os.makedirs(seq, exist_ok=True)
        for i, im in enumerate(pics):
            im.convert("RGB").resize((w, h)).save(os.path.join(seq, "f%06d.png" % i))
        r = subprocess.run([ff, "-v", "error", "-y", "-framerate", str(fps), "-i",
                            os.path.join(seq, "f%06d.png"), "-c:v", "libx264", "-preset", "medium",
                            "-crf", "18", "-pix_fmt", "yuv420p", dst], capture_output=True, text=True)
        if r.returncode != 0:
            return None, "ffmpeg failed: %s" % r.stderr.strip()[-400:]
        return "%s -> %s (%s, encoded at %d fps, %dx%d)" % (
            path, os.path.relpath(dst, state.theme), how, fps, w, h), ""
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def probe_pix(path):
    fp = shutil.which("ffprobe")
    if not fp:
        return ""
    r = subprocess.run([fp, "-v", "error", "-select_streams", "v:0", "-show_entries",
                        "stream=pix_fmt", "-of", "default=nw=1:nk=1", path], capture_output=True, text=True)
    return r.stdout.strip()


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
    files = common.read_upload(h, q.get("name", "")) if p in ("/import-run", "/still", "/import-movie") else []
    fit = q.get("fit")
    if p == "/import-run":
        msg, err = import_run(state, q.get("first", ""), files, fit)
    elif p == "/still":
        msg, err = still(state, q.get("first", ""), q.get("clip", ""), files[0][1], files[0][0], fit)
    elif p == "/reset-run":
        msg, err = "removed: " + ", ".join(reset_run(state, q.get("first", ""), q.get("clip", ""))), ""
    elif p == "/import-movie":
        msg, err = import_movie(state, q.get("path", ""), files, int(q.get("fps", "60") or 60))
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
