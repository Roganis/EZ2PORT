"""The theme as an object (EDITOR-ROADMAP.md step 5): what it changes, its
card, its package, and which theme the editor is writing into.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

    GET  /themes                 the page
    GET  /themes/list            the themes folder: [{dir, name, version, author, current, playing}]
    GET  /themes/diff            every file of the current theme against the game
    POST /themes/remove?path=REL one theme file deleted (a reset)
    POST /themes/restore?path=REL a `.bak1..3` put back over the file it backs up
    GET  /themes/card            the card, and the data's GameVersion
    POST /themes/card            {Name, Version, Author, Description, GameVersion}
    GET  /themes/export          the theme folder as a zip
    POST /themes/import?name=F   a theme zip unpacked into the themes folder
    POST /themes/new             {"name": N} a new empty theme (a card), made current
    POST /themes/switch          {"dir": D} the editor writes into D from now on
    POST /themes/play            {"dir": D} settings.ini's Themes= names it first

A theme is a diff (decision 11): every file in it stands in for a game file
by the same path, or is one of the port's own overlays (screens/*.ini,
text/manifest.ini). Anything else is reported as an ORPHAN - it changes
nothing - so a typo in a folder name shows up here instead of silently
doing nothing.
"""
import io
import os
import re
import shutil
import subprocess
import time
import zipfile

from . import common

CARD_KEYS = ("Name", "Version", "Author", "Description", "GameVersion")
SPELLINGS = {".json": None, ".dds": (".abm", ".bmp"), ".abm": (".bmp",), ".bmp": (".abm",),
             ".mp4": (".spv",), ".wav": (".ssf",), ".ssf": (".wav",)}


def cfg_dir():
    x = os.environ.get("XDG_CONFIG_HOME")
    if x:
        return os.path.join(x, "ez2port")
    h = os.environ.get("HOME")
    if h:
        return os.path.join(h, ".config", "ez2port")
    a = os.environ.get("APPDATA")
    return os.path.join(a, "ez2port") if a else None


def themes_dir(state):
    parent = os.path.dirname(state.theme.rstrip("/\\"))
    if os.path.basename(parent).lower() == "themes":
        return parent
    c = cfg_dir()
    return os.path.join(c, "themes") if c else parent


def read_card(d):
    card = {k: "" for k in CARD_KEYS}
    for leaf in ("theme.ini", "mod.ini"):
        p = os.path.join(d, leaf)
        if os.path.exists(p):
            for sec, kv in common.read_ini(p):
                if sec.lower() in ("theme", "mod"):
                    for k in CARD_KEYS:
                        if k in kv:
                            card[k] = kv[k]
            break
    if not card["Name"]:
        card["Name"] = os.path.basename(d.rstrip("/\\"))
    return card


def write_card(d, card):
    p = os.path.join(d, "theme.ini")
    sec = next((n for n, _ in common.read_ini(p) if n.lower() in ("theme", "mod")), "Theme")
    upd = {sec: {k: (str(card[k]).replace("\n", " ").strip() or None) for k in CARD_KEYS if k in card}}
    if not os.path.exists(p):
        common.ini_merge(p, upd, header=["; a theme's card (ez2/theme.h); GameVersion must match the data's or the port refuses it"])
    else:
        common.ini_merge(p, upd)


def game_version(state):
    r = subprocess.run([state.asset, "gameversion", state.root, "--exe", common.game_exe(state)],
                       capture_output=True, text=True)
    try:
        return int(r.stdout.strip())
    except ValueError:
        return 0


def settings_themes(state):
    p = os.path.join(os.path.dirname(themes_dir(state)), "settings.ini")
    try:
        for line in open(p, encoding="utf-8", errors="replace"):
            m = re.match(r"\s*Themes\s*=\s*([^;\r\n]*)", line)
            if m:
                return p, [t.strip() for t in re.split(r"[;,]", m.group(1)) if t.strip()]
    except OSError:
        pass
    return p, []


def list_themes(state):
    td = themes_dir(state)
    _, playing = settings_themes(state)
    out = []
    if os.path.isdir(td):
        for n in sorted(os.listdir(td), key=str.lower):
            d = os.path.join(td, n)
            if not os.path.isdir(d):
                continue
            c = read_card(d)
            out.append({"dir": d, "folder": n, "name": c["Name"], "version": c["Version"],
                        "author": c["Author"], "game_version": c["GameVersion"],
                        "current": os.path.abspath(d) == os.path.abspath(state.theme),
                        "playing": playing.index(n) + 1 if n in playing else 0})
    if not any(t["current"] for t in out):
        c = read_card(state.theme)
        out.insert(0, {"dir": state.theme, "folder": os.path.basename(state.theme), "name": c["Name"],
                       "version": c["Version"], "author": c["Author"], "game_version": c["GameVersion"],
                       "current": True, "playing": 0})
    return out


def counterpart(state, rel):
    """(kind, what it stands for or None) for one theme file."""
    low = rel.lower()
    parts = low.split("/")
    if parts[0] == "screens" and low.endswith(".ini"):
        port = os.path.join(common.PORT_DIR, "screens", os.path.basename(rel))
        return "manifest", ("screens/" + os.path.basename(rel)) if os.path.exists(port) else None
    if low == "text/manifest.ini" or (parts[0] == "text" and parts[-1] == "manifest.ini"):
        return "text styles", "text/manifest.ini"
    if parts[0] == "text" and low.endswith((".ttf", ".otf", ".ttc")):
        return "font", "(a face text/manifest.ini may name)"
    if low in ("theme.ini", "mod.ini"):
        return "card", "-"
    if re.search(r"\.bak[123]$", low):
        # what a save or an import overwrote (clipedit.rotate_backups)
        return "backup", rel[:rel.rfind(".bak")]
    base, ext = os.path.splitext(rel)
    cands = [rel]
    if ext.lower() == ".json":
        cands = [base]
    elif ext.lower() in SPELLINGS and SPELLINGS[ext.lower()]:
        cands += [base + e for e in SPELLINGS[ext.lower()]]
    for c in cands:
        g = common.resolve_ci(state.root, c)
        if g:
            e = os.path.splitext(c)[1].lower()
            kind = {".str": "clip", ".scr": "scene", ".abm": "texture", ".bmp": "texture",
                    ".spv": "movie", ".ssf": "sound", ".wav": "sound"}.get(e, "file")
            if ext.lower() == ".json":
                kind += " (edited)"
            elif ext.lower() == ".dds":
                kind += " (2x)"
            return kind, os.path.relpath(g, state.root).replace(os.sep, "/")
    return "orphan", None


def diff(state):
    rows, total = [], 0
    for dp, dn, fn in os.walk(state.theme):
        dn.sort()
        for f in sorted(fn):
            full = os.path.join(dp, f)
            rel = os.path.relpath(full, state.theme).replace(os.sep, "/")
            if f.endswith(".tmp"):
                continue
            size = os.path.getsize(full)
            total += size
            kind, stands = counterpart(state, rel)
            rows.append({"path": rel, "size": size, "kind": kind, "for": stands,
                         "mtime": int(os.path.getmtime(full))})
    return {"theme": state.theme, "files": rows, "total": total,
            "orphans": sum(1 for r in rows if r["kind"] == "orphan")}


def safe_join(base, rel):
    p = os.path.abspath(os.path.join(base, rel))
    if not p.startswith(os.path.abspath(base) + os.sep):
        return None
    return p


def remove(state, rel):
    p = safe_join(state.theme, rel)
    if not p or not os.path.isfile(p) or rel.lower() in ("theme.ini", "mod.ini"):
        return "not a removable theme file: %s" % rel
    os.unlink(p)
    for i in (1, 2, 3):                     # and what it backed up (Q2/Q8)
        b = "%s.bak%d" % (p, i)
        if os.path.exists(b):
            os.unlink(b)
    d = os.path.dirname(p)
    while d != os.path.abspath(state.theme) and os.path.isdir(d) and not os.listdir(d):
        os.rmdir(d)
        d = os.path.dirname(d)
    return ""


def export_zip(state):
    buf = io.BytesIO()
    top = os.path.basename(state.theme.rstrip("/\\"))
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
        for dp, dn, fn in os.walk(state.theme):
            for f in fn:
                # the editor's own scratch: a backup is not part of the theme
                if f.endswith(".tmp") or re.search(r"\.bak[123]$", f.lower()):
                    continue
                full = os.path.join(dp, f)
                z.write(full, top + "/" + os.path.relpath(full, state.theme).replace(os.sep, "/"))
    return buf.getvalue(), top


def import_zip(state, data, name, replace=False):
    try:
        z = zipfile.ZipFile(io.BytesIO(data))
    except zipfile.BadZipFile:
        return None, "not a zip"
    names = [n for n in z.namelist() if not n.startswith("__MACOSX")]
    card = next((n for n in names if n.lower().rsplit("/", 1)[-1] in ("theme.ini", "mod.ini")), None)
    if not card:
        return None, "no theme.ini in the zip - is it a theme?"
    prefix = card[:len(card) - len(card.rsplit("/", 1)[-1])]
    info = {}
    for sec, kv in common.read_ini_text(z.read(card).decode("utf-8", "replace")):
        if sec.lower() in ("theme", "mod"):
            info = kv
    # the zip's own top folder (what an export writes, and what settings.ini
    # names), else the card's name, else the zip's
    folder = prefix.strip("/").rsplit("/", 1)[-1] or info.get("Name") or os.path.splitext(name)[0]
    folder = re.sub(r"[^A-Za-z0-9 _.-]", "_", folder).strip(" .") or "imported"
    td = themes_dir(state)
    # one folder per name in ANY case: Windows would merge the two
    same = [n for n in (os.listdir(td) if os.path.isdir(td) else []) if n.lower() == folder.lower()]
    if same:
        folder = same[0]
    dest = os.path.join(td, folder)
    if os.path.abspath(dest) == os.path.abspath(state.theme) and replace:
        return None, "that is the theme being edited - switch to another before replacing it"
    if os.path.exists(dest) and not replace:
        return None, "a theme folder %r already exists - import again with replace" % folder
    tmp = dest + ".importing"
    shutil.rmtree(tmp, ignore_errors=True)
    count = 0
    for n in names:
        if not n.startswith(prefix) or n.endswith("/"):
            continue
        rel = n[len(prefix):]
        p = safe_join(tmp, rel)
        if not p:
            shutil.rmtree(tmp, ignore_errors=True)
            return None, "refused: %s points outside the theme folder" % n
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "wb") as f:
            f.write(z.read(n))
        count += 1
    if os.path.exists(dest):
        shutil.rmtree(dest)
    os.replace(tmp, dest)
    return {"dir": dest, "files": count, "name": folder}, ""


def switch(state, d):
    d = os.path.abspath(d)
    if not os.path.isdir(d):
        return "no such folder"
    state.theme = d
    # every helper process was started with the old --theme
    for attr in ("proc", "thumbproc"):
        pr = getattr(state, attr, None)
        if pr and pr.poll() is None:
            try:
                pr.stdin.write("quit\n")
                pr.stdin.flush()
                pr.wait(timeout=3)
            except (OSError, subprocess.TimeoutExpired):
                pr.kill()
        setattr(state, attr, None)
    state.opened = None
    state._tree = None
    state._clips = None
    thumbs = os.path.join(state.scratch, "thumbs")
    shutil.rmtree(thumbs, ignore_errors=True)
    if getattr(state, "composer", None):
        state.composer.shots = {}
        state.composer.touch()
    if state.rel:
        state.open(state.rel)
    return ""


def play(state, d):
    """Name the theme first on settings.ini's Themes= line (what ez2play plays)."""
    p, cur = settings_themes(state)
    folder = os.path.basename(os.path.abspath(d))
    if os.path.dirname(os.path.abspath(d)) != os.path.abspath(themes_dir(state)):
        return "only a theme inside %s can be named in settings.ini" % themes_dir(state)
    new = [folder] + [t for t in cur if t != folder]
    line = "Themes      = %s" % ";".join(new)
    try:
        text = open(p, encoding="utf-8", errors="replace").read()
    except OSError:
        text = ""
    if re.search(r"(?m)^\s*Themes\s*=", text):
        text = re.sub(r"(?m)^\s*Themes\s*=.*$", line, text, count=1)
    else:
        text = text + ("" if text.endswith("\n") or not text else "\n") + line + "\n"
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "w", encoding="utf-8") as f:
        f.write(text)
    return ""


def handle(h, state, method, u):
    p = u.path
    if not (p == "/themes" or p.startswith("/themes/")):
        return False
    q = common.query(h.path)
    body = h.body_json() if method == "POST" and p not in ("/themes/import",) else None
    if method == "GET" and p == "/themes":
        common.send_page(h, "themes.html")
    elif method == "GET" and p == "/themes/list":
        common.send_json(h, {"dir": themes_dir(state), "themes": list_themes(state)})
    elif method == "GET" and p == "/themes/diff":
        common.send_json(h, diff(state))
    elif method == "POST" and p == "/themes/restore":
        rel = q.get("path", "")
        src = safe_join(state.theme, rel)
        if not src or not os.path.isfile(src) or not re.search(r"\.bak[123]$", rel.lower()):
            h.send(400, "not a backup of this theme: %s" % rel)
            return True
        dst = src[:src.rfind(".bak")]
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        from . import textures
        # READ IT FIRST: the rotation below shifts bak1->bak2->bak3, which
        # would move the file out from under this copy
        with open(src, "rb") as f:
            data = f.read()
        textures.rotate(dst)                    # the current one is kept too
        with open(dst, "wb") as f:
            f.write(data)
        state._tree_dirty = True
        state.drop_thumbs(None)
        if getattr(state, "composer", None):
            state.composer.touch()
        h.send(200, "restored %s over %s" % (rel, os.path.relpath(dst, state.theme)))
    elif method == "POST" and p == "/themes/remove":
        err = remove(state, q.get("path", ""))
        if not err:
            state._tree_dirty = True
            state.drop_thumbs([q.get("path", "")])
            if getattr(state, "composer", None):
                state.composer.touch()
        h.send(400 if err else 200, err or "removed")
    elif method == "GET" and p == "/themes/card":
        common.send_json(h, {"card": read_card(state.theme), "data_version": game_version(state),
                             "dir": state.theme})
    elif method == "POST" and p == "/themes/card":
        gv = str((body or {}).get("GameVersion", "")).strip()
        if gv and not gv.isdigit():
            h.send(400, "GameVersion is a number (or empty)")
            return True
        write_card(state.theme, body or {})
        common.send_json(h, {"card": read_card(state.theme)})
    elif method == "GET" and p == "/themes/export":
        data, top = export_zip(state)
        h.send_response(200)
        h.send_header("Content-Type", "application/zip")
        h.send_header("Content-Disposition", 'attachment; filename="%s-%s.zip"' % (top, time.strftime("%Y%m%d")))
        h.send_header("Content-Length", str(len(data)))
        h.end_headers()
        h.wfile.write(data)
    elif method == "POST" and p == "/themes/import":
        n = int(h.headers.get("Content-Length", "0") or 0)
        res, err = import_zip(state, h.rfile.read(n), q.get("name", ""), "replace" in q)
        if err:
            h.send(400, err)
        else:
            common.send_json(h, res)
    elif method == "POST" and p == "/themes/new":
        name = re.sub(r"[^A-Za-z0-9 _.-]", "_", (body or {}).get("name", "")).strip()
        if not name:
            h.send(400, "a theme needs a name")
            return True
        d = os.path.join(themes_dir(state), name)
        if os.path.exists(d):
            h.send(400, "%s already exists" % d)
            return True
        os.makedirs(d)
        write_card(d, {"Name": name, "Version": "0.1", "Author": os.environ.get("USER", ""),
                       "Description": "", "GameVersion": str(game_version(state) or "")})
        switch(state, d)
        common.send_json(h, {"dir": d})
    elif method == "POST" and p == "/themes/switch":
        err = switch(state, (body or {}).get("dir", ""))
        h.send(400 if err else 200, err or "now editing " + state.theme)
    elif method == "POST" and p == "/themes/play":
        err = play(state, (body or {}).get("dir", ""))
        h.send(400 if err else 200, err or "settings.ini: Themes now starts with it")
    else:
        h.send(404, "not here")
    return True


