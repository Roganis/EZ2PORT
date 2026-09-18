"""Sounds (EDITOR-ROADMAP.md step 7): a theme's replacement for a game sound.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

The game's sounds are `.ssf` (ez2/ssf.h: an 18-byte header and raw PCM);
the screens ask for `.wav` names and the port swaps them. The mixer plays
16-bit, one or two channels, so a dropped file becomes exactly that:
`ez2asset from-wav`, with ffmpeg first for anything that is not plain PCM
or float WAV (mp3, ogg, flac, ADPCM...).

    GET  /sound?path=GAME           the sound as WAV (the theme's copy first) - plays in the page
    POST /sound/import?path=GAME&name=FILE   body: an audio file -> <theme>/<path>.ssf
    POST /sound/reset?path=GAME     the theme's copy deleted

A running ez2play re-reads a changed sound in place (ezaudio.c
sound_reload_from, the inspector's watch), so the next play is the new one.
"""
import os
import shutil
import subprocess
import tempfile

from . import common, textures


def game_sound(state, rel):
    """(root, file) of the sound a game path names: .ssf for .wav, either spelling."""
    base, ext = os.path.splitext(rel)
    cands = [rel] + ([base + ".ssf"] if ext.lower() == ".wav" else [base + ".wav"] if ext.lower() == ".ssf" else [])
    for root in (state.theme, state.root):
        for c in cands:
            f = common.resolve_ci(root, c)
            if f:
                return root, f
    return None, None


def to_wav(state, rel):
    root, f = game_sound(state, rel)
    if not f:
        return None, "no sound %s" % rel
    if f.lower().endswith(".wav"):
        with open(f, "rb") as fh:
            return fh.read(), ""
    fd, out = tempfile.mkstemp(suffix=".wav", dir=state.scratch)
    os.close(fd)
    r = subprocess.run([state.asset, "to-wav", f, out], capture_output=True, text=True)
    try:
        if r.returncode != 0:
            return None, (r.stderr or r.stdout).strip()
        with open(out, "rb") as fh:
            return fh.read(), ""
    finally:
        os.unlink(out)


def import_sound(state, rel, name, data):
    g = None
    base, ext = os.path.splitext(rel)
    for c in ([rel, base + ".ssf"] if ext.lower() == ".wav" else [rel]):
        g = common.resolve_ci(state.root, c)
        if g:
            break
    if not g:
        return None, "%s is not a sound of the game - a theme replaces files, it does not add them" % rel
    drel = os.path.relpath(g, state.root)
    dst = os.path.join(state.theme, os.path.splitext(drel)[0] + ".ssf")
    tmp = tempfile.mkdtemp(dir=state.scratch)
    try:
        src = os.path.join(tmp, "in" + (os.path.splitext(name)[1].lower() or ".wav"))
        with open(src, "wb") as f:
            f.write(data)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        textures.rotate(dst)                    # keep what it overwrites (Q8)
        r = subprocess.run([state.asset, "from-wav", src, dst], capture_output=True, text=True)
        how = ""
        if r.returncode != 0:
            ff = shutil.which("ffmpeg")
            if not ff:
                return None, "%s (and no ffmpeg on the PATH to convert it)" % (r.stderr or r.stdout).strip()
            pcm = os.path.join(tmp, "pcm.wav")
            c = subprocess.run([ff, "-v", "error", "-y", "-i", src, "-vn", "-c:a", "pcm_s16le", pcm],
                               capture_output=True, text=True)
            if c.returncode != 0:
                return None, "ffmpeg cannot read %s: %s" % (name, c.stderr.strip()[-300:])
            r = subprocess.run([state.asset, "from-wav", pcm, dst], capture_output=True, text=True)
            if r.returncode != 0:
                return None, (r.stderr or r.stdout).strip()
            how = " (decoded by ffmpeg)"
        # the port resolves the .ssf; a stray .wav copy in the theme would confuse the diff
        for alt in (os.path.splitext(dst)[0] + ".wav",):
            if os.path.exists(alt):
                os.unlink(alt)
        info = r.stdout.strip().split("(", 1)[-1].rstrip(")")
        return "%s -> %s (%s)%s" % (rel, os.path.relpath(dst, state.theme), info, how), ""
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def reset(state, rel):
    gone = []
    base = os.path.splitext(rel)[0]
    for e in (".ssf", ".wav"):
        f = common.resolve_ci(state.theme, base + e)
        if f:
            for p in [f] + ["%s.bak%d" % (f, i) for i in (1, 2, 3)]:
                if os.path.exists(p):
                    os.unlink(p)
                    gone.append(os.path.relpath(p, state.theme))
    return gone


def handle(h, state, method, u):
    p = u.path
    if p not in ("/sound", "/sound/import", "/sound/reset"):
        return False
    q = common.query(h.path)
    rel = q.get("path", "").replace("\\", "/")
    if method == "GET" and p == "/sound":
        data, err = to_wav(state, rel)
        if data is None:
            h.send(404, err)
        else:
            h.send_response(200)
            h.send_header("Content-Type", "audio/wav")
            h.send_header("Content-Length", str(len(data)))
            if "download" in q:
                h.send_header("Content-Disposition", 'attachment; filename="%s.wav"' %
                              os.path.splitext(os.path.basename(rel))[0])
            h.end_headers()
            h.wfile.write(data)
    elif method == "POST" and p == "/sound/import":
        files = common.read_upload(h, q.get("name", "sound.wav"))
        msg, err = import_sound(state, rel, files[0][0], files[0][1])
        if msg:
            textures.invalidate(state, [rel])
        h.send(400 if err else 200, err or msg)
    elif method == "POST" and p == "/sound/reset":
        gone = reset(state, rel)
        textures.invalidate(state, [rel])
        h.send(200, "removed: " + (", ".join(gone) or "nothing"))
    else:
        h.send(404, "not here")
    return True
