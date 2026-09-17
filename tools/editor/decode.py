"""One decoder for everything a theme author drops on the editor.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

A drop is a picture, a run of pictures, or a video, and the chain that
turns any of them into RGBA is the same everywhere:

  1. Pillow - PNG, JPEG, WebP, AVIF, BMP, GIF, TIFF, TGA, DDS, PSD, ICO,
     JPEG 2000 and the rest of its readers, including the animated ones.
  2. `ez2asset png` - the GAME's own `.abm` (and a pack `.dds`), so art
     moves between themes, packs and the tree by dropping the file itself.
  3. SVG (and PDF/EPS) through rsvg-convert or ImageMagick, RENDERED AT
     THE TARGET SIZE, so vector art lands sharp instead of resampled.
  4. ffmpeg - any video it reads, as frames; one frame where a picture is
     wanted.
  5. ImageMagick (`magick`/`convert`) as the last resort, which picks up
     HEIC, JXL and whatever else the machine has delegates for.

What is missing is named in the error, not guessed at: a drop that cannot
be decoded says which of the four tools were tried.

SIZE. A texture keeps the game's size (MODDING.md decision 11 is about
files, not pixels - the game's own layout assumes them), so a picture of
another size is refused unless the caller asks to fit it:

    contain  the whole picture inside the frame, the rest transparent
    cover    fill the frame and crop the overflow
    stretch  ignore the aspect ratio

Vector sources skip this: they are rendered at the exact size.
"""
import io
import os
import shutil
import subprocess
import tempfile

from . import common

VECTOR_EXT = (".svg", ".svgz", ".pdf", ".ai", ".eps")
GAME_EXT = (".abm", ".dds")


def _pillow():
    from PIL import Image
    return Image


def have(tool):
    return shutil.which(tool)


def magick():
    return have("magick") or have("convert")


def is_video(path):
    """ffprobe's answer: (1, codec, (w, h)) when the file has a video stream
    that is not a still picture."""
    fp = have("ffprobe")
    if not fp:
        return False, "", (0, 0)
    r = subprocess.run([fp, "-v", "error", "-select_streams", "v:0", "-show_entries",
                        "stream=codec_name,nb_frames,avg_frame_rate,width,height",
                        "-of", "default=nw=1", path], capture_output=True, text=True)
    f = {}
    for line in r.stdout.splitlines():
        k, _, v = line.partition("=")
        f[k] = v
    codec = f.get("codec_name", "")
    if not codec:
        return False, "", (0, 0)
    still = (codec in ("png", "mjpeg", "bmp", "gif", "webp", "tiff") and
             f.get("nb_frames", "") in ("1", "N/A") and f.get("avg_frame_rate", "") in ("0/0", "", "N/A"))
    try:
        size = (int(f.get("width", 0)), int(f.get("height", 0)))
    except ValueError:
        size = (0, 0)
    return (not still), codec, size


def fit_image(im, w, h, mode):
    """`im` at exactly w x h. mode: contain | cover | stretch; None or
    "refuse" returns None when the size differs."""
    Image = _pillow()
    if im.size == (w, h):
        return im
    if not mode or mode == "refuse":
        return None
    if mode == "stretch":
        return im.resize((w, h), Image.LANCZOS)
    sw, sh = im.size
    s = min(w / sw, h / sh) if mode == "contain" else max(w / sw, h / sh)
    nw, nh = max(1, round(sw * s)), max(1, round(sh * s))
    scaled = im.resize((nw, nh), Image.LANCZOS)
    out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    out.paste(scaled, ((w - nw) // 2, (h - nh) // 2))
    return out


def _write_tmp(state, data, name):
    tmp = tempfile.mkdtemp(dir=state.scratch)
    p = os.path.join(tmp, "in" + (os.path.splitext(name)[1].lower() or ".bin"))
    with open(p, "wb") as f:
        f.write(data)
    return tmp, p


def _vector(state, path, size):
    """An SVG / PDF / EPS rendered at `size` (or its own size), as a PIL image."""
    Image = _pillow()
    out = path + ".png"
    w, h = size or (0, 0)
    if path.lower().endswith((".svg", ".svgz")) and have("rsvg-convert"):
        cmd = ["rsvg-convert", "-o", out]
        if w and h:
            cmd += ["-w", str(w), "-h", str(h)]
        cmd.append(path)
        if subprocess.run(cmd, capture_output=True).returncode == 0 and os.path.exists(out):
            return Image.open(out).convert("RGBA"), "rsvg-convert"
    m = magick()
    if m:
        cmd = [m, "-background", "none"]
        if w and h:
            cmd += ["-density", "300"]
        cmd += [path]
        if w and h:
            cmd += ["-resize", "%dx%d!" % (w, h)]
        cmd += [out]
        if subprocess.run(cmd, capture_output=True).returncode == 0 and os.path.exists(out):
            return Image.open(out).convert("RGBA"), os.path.basename(m)
    return None, ""


def _game_texture(state, path):
    Image = _pillow()
    out = path + ".png"
    r = subprocess.run([state.asset, "png", "--no-key", path, out], capture_output=True, text=True)
    if r.returncode == 0 and os.path.exists(out):
        return Image.open(out).convert("RGBA"), "ez2asset"
    return None, ""


def _video_frames(state, path, size, limit=0):
    """Frames of a video as PIL images, scaled to `size` when given."""
    Image = _pillow()
    ff = have("ffmpeg")
    if not ff:
        return [], "no ffmpeg"
    d = os.path.join(os.path.dirname(path), "frames")
    os.makedirs(d, exist_ok=True)
    cmd = [ff, "-v", "error", "-i", path]
    if size:
        cmd += ["-vf", "scale=%d:%d:flags=lanczos,format=rgba" % size]
    else:
        cmd += ["-vf", "format=rgba"]
    if limit:
        cmd += ["-frames:v", str(limit)]
    cmd += ["-an", os.path.join(d, "f%06d.png")]
    r = subprocess.run(cmd, capture_output=True, text=True)
    names = sorted(os.listdir(d))
    if not names:
        return [], (r.stderr or "ffmpeg decoded no frames").strip()[-300:]
    return [Image.open(os.path.join(d, n)).convert("RGBA") for n in names], ""


def to_image(state, data, name, size=None, fit=None):
    """A dropped file as one RGBA image. `size` (w, h) is what the target
    wants: a vector is rendered at it, a picture of another size is fitted
    per `fit` or refused. Returns (image, how, error)."""
    Image = _pillow()
    low = (name or "").lower()
    tmp, path = _write_tmp(state, data, name or "drop.png")
    try:
        im, how = None, ""
        if low.endswith(VECTOR_EXT) or data[:5] == b"<?xml" or data[:4] == b"<svg":
            im, how = _vector(state, path, size)
        if im is None and not low.endswith(GAME_EXT):
            try:
                im = Image.open(io.BytesIO(data))
                im.load()
                im = im.convert("RGBA")
                how = "Pillow"
            except Exception:                            # noqa: BLE001
                im = None
        if im is None:
            im, how = _game_texture(state, path)         # an .abm or .dds of the game's
        if im is None:
            video, codec, _native = is_video(path)
            if video:
                frames, err = _video_frames(state, path, size, limit=1)
                if frames:
                    im, how = frames[0], "ffmpeg (%s, first frame)" % codec
        if im is None and magick():
            out = path + ".png"
            if subprocess.run([magick(), path, out], capture_output=True).returncode == 0 and os.path.exists(out):
                im, how = Image.open(out).convert("RGBA"), os.path.basename(magick())
        if im is None:
            return None, "", ("cannot read %s - tried Pillow, ez2asset, %s%s and %s"
                              % (name, "rsvg-convert" if have("rsvg-convert") else "(no rsvg-convert)",
                                 "" if have("ffmpeg") else " (no ffmpeg)",
                                 os.path.basename(magick()) if magick() else "(no ImageMagick)"))
        if size and im.size != tuple(size):
            fitted = fit_image(im, size[0], size[1], fit)
            if fitted is None:
                return None, how, ("%s is %dx%d; the game's is %dx%d" % (name, im.size[0], im.size[1], size[0], size[1]))
            im, how = fitted, how + ", %s to %dx%d" % (fit, size[0], size[1])
        return im, how, ""
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def to_frames(state, files, size=None, fit=None):
    """A run's frames from what was dropped: `files` is [(name, bytes)] - a
    zip, a folder's files, several pictures, an animated picture, a video,
    or any mix. Returns (images, how, error), in natural name order."""
    import re
    import zipfile
    Image = _pillow()
    out, hows = [], []

    def natural(n):
        return [int(t) if t.isdigit() else t.lower() for t in re.split(r"(\d+)", n)]

    items = []
    for name, data in files:
        if name.lower().endswith(".zip") or data[:4] == b"PK\x03\x04":
            try:
                z = zipfile.ZipFile(io.BytesIO(data))
            except zipfile.BadZipFile:
                return None, "", "%s is not a readable zip" % name
            inner = [n for n in z.namelist() if not n.endswith("/") and not n.startswith("__MACOSX")]
            items += [(n, z.read(n)) for n in sorted(inner, key=natural)]
        else:
            items.append((name, data))
    if len(items) > 1:
        items.sort(key=lambda it: natural(it[0]))
    stills = 0
    for name, data in items:
        # a picture first (Pillow answers without a subprocess), animated or
        # not; only what it cannot read is probed as a video
        im, n = None, 1
        if not name.lower().endswith(VECTOR_EXT + GAME_EXT):
            try:
                im = Image.open(io.BytesIO(data))
                n = getattr(im, "n_frames", 1)
            except Exception:                            # noqa: BLE001
                im = None
        if im is not None and n > 1:
            from PIL import ImageSequence
            for fr in ImageSequence.Iterator(im):
                out.append(fr.convert("RGBA"))
            hows.append("%d frames of %s" % (n, name))
            continue
        if im is not None:
            out.append(im.convert("RGBA"))
            stills += 1
            continue
        tmp, path = _write_tmp(state, data, name)
        try:
            video, codec, native = is_video(path)
            if video:
                frames, err = _video_frames(state, path, size)
                if not frames:
                    return None, "", "%s: %s" % (name, err)
                out += frames
                # a video is scaled to the frames' size rather than refused,
                # since its shape almost never matches - but say so
                scaled = ""
                if size and native and native != tuple(size):
                    scaled = " scaled from %dx%d" % native
                hows.append("%d frames of %s (%s%s)" % (len(frames), name, codec, scaled))
                continue
        finally:
            shutil.rmtree(tmp, ignore_errors=True)
        one, how, err = to_image(state, data, name, size, fit)
        if one is None:
            return None, "", err
        out.append(one)
        hows.append("%s (%s)" % (name, how))
    if stills:
        hows.insert(0, "%d picture%s" % (stills, "" if stills == 1 else "s"))
    if not out:
        return None, "", "nothing to import"
    return out, ", ".join(hows[:3]) + ("..." if len(hows) > 3 else ""), ""


def key_white(im, threshold=230):
    """A near-white background turned BLACK (and transparent), for the
    layers the engine draws additively - there black is the transparency, so
    art that came on white (a GIF from the web) shows as a white box
    otherwise. Only pixels connected to the border are taken, so white
    INSIDE the subject stays."""
    Image = _pillow()
    im = im.convert("RGBA")
    w, h = im.size
    px = im.load()

    def whiteish(p):
        return p[0] >= threshold and p[1] >= threshold and p[2] >= threshold

    seen = bytearray(w * h)
    stack = []
    for x in range(w):
        for y in (0, h - 1):
            if whiteish(px[x, y]):
                stack.append((x, y))
    for y in range(h):
        for x in (0, w - 1):
            if whiteish(px[x, y]):
                stack.append((x, y))
    while stack:
        x, y = stack.pop()
        i = y * w + x
        if seen[i]:
            continue
        seen[i] = 1
        px[x, y] = (0, 0, 0, 0)
        for nx, ny in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)):
            if 0 <= nx < w and 0 <= ny < h and not seen[ny * w + nx] and whiteish(px[nx, ny]):
                stack.append((nx, ny))
    return im


def png_bytes(im):
    b = io.BytesIO()
    im.save(b, "PNG")
    return b.getvalue()
