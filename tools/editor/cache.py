"""The editor's caches, kept between launches (EDITOR-ROADMAP.md O4).

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

Thumbnails and screen shots used to live in the session's scratch folder,
which is removed when the editor ends - so every launch re-thumbnailed and
re-shot everything the author looked at. They live here instead:

    <config>/ez2port/cache/editor/{thumbs,shots}/

EVERY ENTRY IS KEYED ON ITS OWN SOURCE, not on the theme as a whole:

  a thumbnail  the game path, `big`, and the mtime and size of the FILE
               THAT ANSWERED (the theme's copy when it has one, else the
               game's) - so an import invalidates that one thumbnail and
               nothing else, and a game-data change invalidates it too;
               a clip's also takes the theme files beside it, since its
               picture is drawn from the textures in its own folder

  a shot       the screen, whether the theme was on, wide, the format -
               and a stamp of the WHOLE theme, because any art a screen
               draws can change its picture

A stale key is never read: it is simply a different file name, so nothing
has to be invalidated by hand. The folder is capped by BYTES (a count says
nothing when a shot is 3 MB and a thumbnail is 8 KB): oldest first, at
startup.
"""
import hashlib
import os

CAP_BYTES = 512 * 1024 * 1024


def root():
    from . import themes
    c = themes.cfg_dir()
    return os.path.join(c, "cache", "editor") if c else None


def _dir(kind):
    r = root()
    if not r:
        return None
    d = os.path.join(r, kind)
    try:
        os.makedirs(d, exist_ok=True)
    except OSError:
        return None
    return d


def stamp(path):
    """(mtime_ns, size) of a file, or None - what makes a key go stale."""
    try:
        st = os.stat(path)
        return (st.st_mtime_ns, st.st_size)
    except OSError:
        return None


def dir_stamp(path):
    """The same for a folder's files, one level (a clip's textures live
    beside it). Cheap: a theme folder holds a handful of files."""
    out = []
    try:
        for n in sorted(os.listdir(path)):
            s = stamp(os.path.join(path, n))
            if s:
                out.append((n, s[0], s[1]))
    except OSError:
        pass
    return tuple(out)


def theme_stamp(theme):
    """Every file of a theme with its mtime and size - a shot's source."""
    out = []
    for dp, dn, fn in os.walk(theme or ""):
        dn.sort()
        for n in sorted(fn):
            s = stamp(os.path.join(dp, n))
            if s:
                out.append((os.path.relpath(os.path.join(dp, n), theme), s[0], s[1]))
    return tuple(out)


def key(*parts):
    h = hashlib.sha1()
    for p in parts:
        h.update(repr(p).encode("utf-8", "replace"))
        h.update(b"\x00")
    return h.hexdigest()


def get(kind, k, ext):
    d = _dir(kind)
    if not d:
        return None
    p = os.path.join(d, k + ext)
    try:
        with open(p, "rb") as f:
            data = f.read()
        os.utime(p, None)            # touched: the trim drops the oldest
        return data
    except OSError:
        return None


def put(kind, k, ext, data):
    d = _dir(kind)
    if not d:
        return
    p = os.path.join(d, k + ext)
    try:
        with open(p + ".tmp", "wb") as f:
            f.write(data)
        os.replace(p + ".tmp", p)
    except OSError:
        pass


def trim(cap=CAP_BYTES):
    """Hold the cache under `cap` BYTES, oldest first. Returns what it
    removed, in bytes."""
    r = root()
    if not r or not os.path.isdir(r):
        return 0
    files = []
    total = 0
    for dp, dn, fn in os.walk(r):
        for n in fn:
            p = os.path.join(dp, n)
            try:
                st = os.stat(p)
            except OSError:
                continue
            files.append((st.st_atime, st.st_size, p))
            total += st.st_size
    if total <= cap:
        return 0
    files.sort()
    freed = 0
    for _, size, p in files:
        if total - freed <= cap:
            break
        try:
            os.unlink(p)
            freed += size
        except OSError:
            pass
    return freed
