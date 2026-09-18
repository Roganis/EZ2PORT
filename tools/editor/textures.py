"""Texture round-trip (EDITOR-ROADMAP.md step 2): paint outside, import back.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

    GET  /download?path=GAME[&clip=GAME][&key=black|none]
         one texture as PNG (the theme's copy when it has one); `clip` names
         the clip drawing it, so an additive or mask layer exports unkeyed
    POST /download.zip   {"paths": [GAME...], "clips": [GAME...], "name": "x"}
         a zip: <game path>.png for each texture (and every texture of each
         clip), plus README.txt saying which are additive and which masks
    POST /import?path=GAME&name=FILE[&fit=contain|cover|stretch]
         body: any picture decode.py reads (PNG, JPEG, WebP, AVIF, TIFF,
         TGA, PSD, an .abm or .dds of the game's, an SVG, a video's first
         frame), or a zip of them, written into the theme IN THE GAME
         FILE'S FORMAT (32-bit keeps alpha, 24-bit is flattened on black);
         2x the game's size -> BC3 .dds (the pack convention); another size
         is refused unless `fit` says how to scale it
    POST /reset?path=GAME   the theme's copy (any spelling) deleted

The format comes from the game's file, never from the picture: an exported
24-bit texture is keyed (black -> alpha 0), so "alpha varies -> 32-bit"
would turn every unchanged texture into a different kind of file.
"""
import io
import json
import os
import subprocess
import tempfile
import zipfile

from . import common, decode

import hdpack  # noqa: E402  write_abm32, write_abm24


def rotate(path):
    """Keep the theme's previous version of a file an import overwrites
    (Q8): `reset` only goes back to the GAME's, so a second import used to
    bury the first beyond recovery. clipedit.rotate_backups does the work."""
    import clipedit
    clipedit.rotate_backups(path)

TEX_EXT = (".abm", ".bmp", ".dds")
ADDITIVE = {(2, 2), (5, 2)}
MASK = {(9, 6)}


def is_mask_name(rel):
    b = os.path.splitext(os.path.basename(rel))[0].lower()
    return b.endswith(("_m", "_mask", "_m_tex")) or "_mask" in b


def clip_blends(state, clip_rels):
    """{texture norm rel: {(src, dst), ...}} for the textures the clips draw."""
    out = {}
    files = [common.resolve_ci(state.theme, c) or common.resolve_ci(state.root, c) for c in clip_rels]
    files = [f for f in files if f and f.lower().endswith(".str")]
    if not files:
        return out
    r = subprocess.run([state.asset, "stats"] + files, capture_output=True, text=True)
    for line in r.stdout.splitlines():
        c = line.split("\t")
        if len(c) < 8 or c[0] != "str" or not c[5]:
            continue
        base = os.path.dirname(c[1])
        rel = os.path.relpath(os.path.join(base, c[5]), state.root if c[1].startswith(state.root) else state.theme)
        try:
            out.setdefault(common.norm(rel), set()).add((int(c[6]), int(c[7])))
        except ValueError:
            pass
    return out


def game_file(state, rel):
    return common.texture_file(state.root, rel)


def theme_files(state, rel):
    """Every spelling of `rel` the theme holds (.abm / .bmp / .dds)."""
    base = os.path.splitext(rel)[0]
    out = []
    for ext in TEX_EXT:
        f = common.resolve_ci(state.theme, base + ext)
        if f:
            out.append(f)
    return out


def dest_rel(state, rel):
    """The game file's own relative spelling (the tree holds .abm)."""
    g = game_file(state, rel)
    return os.path.relpath(g, state.root) if g else None


def to_png(state, src, keyed):
    fd, out = tempfile.mkstemp(suffix=".png", dir=state.scratch)
    os.close(fd)
    if src.lower().endswith(".dds"):
        # the pack's BC3: decode through Pillow when it can, else refuse
        try:
            from PIL import Image
            Image.open(src).save(out)
        except Exception as e:  # noqa: BLE001
            return None, "cannot decode %s: %s" % (src, e)
    else:
        info = common.asset_info(state.asset, src)
        flag = "--key-black" if keyed and info and info[2] != 32 else "--no-key"
        r = subprocess.run([state.asset, "png", flag, src, out], capture_output=True, text=True)
        if r.returncode != 0:
            return None, (r.stderr or r.stdout).strip()
    with open(out, "rb") as f:
        data = f.read()
    os.unlink(out)
    return data, ""


def export_one(state, rel, blends=None, key=None):
    """(png bytes, error, note) for a texture: the theme's copy first."""
    mine = [f for f in theme_files(state, rel) if not f.lower().endswith(".dds")] or theme_files(state, rel)
    src = mine[0] if mine else game_file(state, rel)
    if not src:
        return None, "%s is in neither the theme nor the game" % rel, ""
    b = (blends or {}).get(common.norm(rel), set())
    additive = bool(b) and b <= ADDITIVE
    mask = (bool(b) and b <= MASK) or is_mask_name(rel)
    keyed = key != "none" and not additive and not mask if key != "black" else True
    data, err = to_png(state, src, keyed)
    note = "additive (black is transparent, no alpha)" if additive else "mask (keep it black and white)" if mask else ""
    return data, err, note


def import_picture(state, rel, data, name="", fit=None):
    """Write one dropped file into the theme at `rel`, in the format of the
    GAME's file. Anything decode.py reads is accepted (pictures, the game's
    own .abm, vectors, a video's first frame); `fit` (contain / cover /
    stretch) scales a picture of another size. Returns (message, error)."""
    g = game_file(state, rel)
    if not g:
        return None, "%s is not a texture of the game - a theme replaces files, it does not add them" % rel
    info = common.asset_info(state.asset, g)
    if not info:
        return None, "cannot read the game's %s" % g
    gw, gh, bpp = info
    vector = (name or rel).lower().endswith(decode.VECTOR_EXT)
    # a vector is RENDERED at the size that is wanted; everything else is
    # decoded as it is, so a 2x picture can still become the pack's .dds
    im, how, err = decode.to_image(state, data, name or os.path.basename(rel),
                                   (gw, gh) if vector else None, fit)
    if im is None:
        return None, err
    w, h = im.size
    drel = os.path.relpath(g, state.root)
    base = os.path.join(state.theme, os.path.splitext(drel)[0])
    old = theme_files(state, rel)
    if (w, h) not in ((gw, gh), (gw * 2, gh * 2)):
        fitted = decode.fit_image(im, gw, gh, fit)
        if fitted is None:
            return None, ("%s is %dx%d; the game's is %dx%d (or %dx%d for a 2x pack copy). "
                          "Drop it again with fit=contain, cover or stretch to scale it."
                          % (name or rel, w, h, gw, gh, gw * 2, gh * 2))
        im = fitted
        how += ", %s to %dx%d" % (fit, gw, gh)
        w, h = im.size
    if (w, h) == (gw, gh):
        dst = base + os.path.splitext(drel)[1]
        rotate(dst)
        if bpp == 32:
            hdpack.write_abm32(dst, im.tobytes(), w, h)
            kind = "32-bit with its alpha"
        else:
            from PIL import Image
            flat = Image.new("RGBA", im.size, (0, 0, 0, 255))
            flat.alpha_composite(im)
            hdpack.write_abm24(dst, flat.convert("RGB").tobytes(), w, h)
            kind = "24-bit on black"
    else:
        dst = base + ".dds"
        rotate(dst)
        fd, tmp = tempfile.mkstemp(suffix=".abm", dir=state.scratch)
        os.close(fd)
        hdpack.write_abm32(tmp, im.tobytes(), w, h)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        r = subprocess.run([state.asset, "dds", tmp, dst], capture_output=True, text=True)
        os.unlink(tmp)
        if r.returncode != 0:
            return None, "ez2asset dds failed: %s" % (r.stderr or r.stdout).strip()
        kind = "BC3 .dds at 2x (the pack's form)"
    # one spelling per texture: the .dds would win over a new .abm
    for f in old:
        if os.path.abspath(f) != os.path.abspath(dst):
            os.unlink(f)
    return "%s -> %s (%s%s)" % (rel, os.path.relpath(dst, state.theme), kind,
                                (", read by " + how) if how else ""), ""


def game_rel_of(state, name):
    """A dropped file's own game path, when its name is one (a folder drop
    keeps `system/...` in the name); else None."""
    stem = os.path.splitext(name)[0] if name.lower().endswith(".png") else name
    for cand in (name, stem):
        if ("/" in cand or "\\" in cand) and game_file(state, cand):
            return cand
    return None


def import_any(state, rel, name, data, fit=None):
    if name.lower().endswith(".zip") or data[:4] == b"PK\x03\x04":
        msgs, errs = [], []
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            for n in z.namelist():
                if n.endswith("/") or n.startswith("__MACOSX"):
                    continue
                # <game path>.png as the export writes it, or the game path
                # itself with any picture behind it
                r = n[:-4] if n.lower().endswith(".png") else n
                if not game_file(state, r) and game_file(state, os.path.splitext(n)[0]):
                    r = os.path.splitext(n)[0]
                m, e = import_picture(state, r, z.read(n), os.path.basename(n), fit)
                (msgs if m else errs).append(m or e)
        if not msgs and not errs:
            return None, "the zip holds no <game path>.png"
        return "\n".join(msgs + (["NOT imported:"] + errs if errs else [])), ""
    if not rel:
        return None, "no target path"
    return import_picture(state, rel, data, name, fit)


def reset(state, rel):
    """The theme's copy of a texture, and the backups of it: "reset" says
    the theme no longer carries this file, and a theme is a DIFF (decision
    11) - a stray `.bak` would ride along in the exported zip."""
    gone = []
    for f in theme_files(state, rel):
        for p in [f] + ["%s.bak%d" % (f, i) for i in (1, 2, 3)]:
            if os.path.exists(p):
                os.unlink(p)
                gone.append(os.path.relpath(p, state.theme))
    return gone


def invalidate(state, paths=None):
    """A theme write happened. `paths` are the GAME paths it touched: their
    thumbnails go and the tree is re-badged (milliseconds). None means "no
    idea" - a theme switch, an import zip - and wipes both (O2)."""
    state._tree_dirty = True
    if paths is None:
        state._tree = None
    c = getattr(state, "composer", None)
    if c:
        c.touch()
    state.drop_thumbs(paths)


def zip_export(state, paths, clips):
    blends = clip_blends(state, clips)
    want = list(dict.fromkeys(paths))
    for c in clips:
        f = common.resolve_ci(state.root, c)
        if not f:
            continue
        r = subprocess.run([state.asset, "stats", f], capture_output=True, text=True)
        for line in r.stdout.splitlines():
            cc = line.split("\t")
            if len(cc) > 5 and cc[0] == "str" and cc[5]:
                rel = os.path.relpath(os.path.join(os.path.dirname(f), cc[5]), state.root)
                if game_file(state, rel):
                    want.append(rel.replace(os.sep, "/"))
    want = list(dict.fromkeys(want))
    buf = io.BytesIO()
    notes = []
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
        for rel in want:
            g = game_file(state, rel)
            if not g:
                continue
            drel = os.path.relpath(g, state.root).replace(os.sep, "/")
            data, err, note = export_one(state, drel, blends)
            if data is None:
                notes.append("%s: %s" % (drel, err))
                continue
            z.writestr(drel + ".png", data)
            info = common.asset_info(state.asset, g)
            size = "%dx%d %d-bit" % info if info else "?"
            notes.append("%s  %s%s" % (drel, size, ("  " + note) if note else ""))
        z.writestr("README.txt", README + "\n".join(notes) + "\n")
    return buf.getvalue()


README = """Textures exported by the EZ2 theme editor.

Each file is <game path>.png. Paint it at the SAME size (or exactly twice
it, for a sharp HD copy) and drop the whole zip back on the editor's import:
every file goes into your theme at its game path, in the game file's format.

  24-bit textures come out with black keyed to transparent, the way the game
  draws them; they are written back flattened on black.
  32-bit textures keep their own alpha.
  ADDITIVE textures are exported as they are: black is the transparency,
  alpha is ignored - paint on black.
  MASKS decide where the plate beside them shows: keep them black and white.

"""


def handle(h, state, method, u):
    p = u.path
    if p not in ("/download", "/download.zip", "/import", "/reset"):
        return False
    q = common.query(h.path)
    rel = q.get("path", "").replace("\\", "/")
    if method == "GET" and p == "/download":
        blends = clip_blends(state, [q["clip"]]) if q.get("clip") else {}
        data, err, _ = export_one(state, rel, blends, q.get("key"))
        if data is None:
            h.send(404, err)
            return True
        h.send_response(200)
        h.send_header("Content-Type", "image/png")
        h.send_header("Content-Disposition", 'attachment; filename="%s.png"' % os.path.basename(rel))
        h.send_header("Content-Length", str(len(data)))
        h.end_headers()
        h.wfile.write(data)
    elif method == "POST" and p == "/download.zip":
        body = h.body_json() or {}
        data = zip_export(state, body.get("paths", []), body.get("clips", []))
        name = "".join(ch if ch.isalnum() or ch in "-_" else "_" for ch in body.get("name", "textures"))
        h.send_response(200)
        h.send_header("Content-Type", "application/zip")
        h.send_header("Content-Disposition", 'attachment; filename="%s.zip"' % name)
        h.send_header("Content-Length", str(len(data)))
        h.end_headers()
        h.wfile.write(data)
    elif method == "POST" and p == "/import":
        files = common.read_upload(h, q.get("name", ""))
        msgs, errs = [], []
        for name, data in files:
            # several files at once: each goes to its own game path when the
            # drop named one (a folder), else they all target `path`
            target = rel if len(files) == 1 else (rel if not game_rel_of(state, name) else game_rel_of(state, name))
            m, e = import_any(state, target, name, data, q.get("fit"))
            (msgs if m else errs).append(m or e)
        msg, err = "\n".join(msgs), "\n".join(errs) if errs and not msgs else ""
        if errs and msgs:
            msg += "\nNOT imported:\n" + "\n".join(errs)
        touched = [rel] if len(files) == 1 else None
        if msg:
            invalidate(state, touched)
        h.send(400 if err else 200, err or msg)
    elif method == "POST" and p == "/reset":
        gone = reset(state, rel)
        invalidate(state, [rel])
        h.send(200, json.dumps({"removed": gone}), "application/json")
    else:
        h.send(404, "not here")
    return True
