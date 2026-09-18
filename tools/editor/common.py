"""Pieces every editor page shares: tools, paths, ini edits, ez2play runs.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.
"""
import json
import os
import re
import subprocess
import sys
import urllib.parse

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(HERE)
PORT_DIR = os.path.dirname(TOOLS)
sys.path.insert(0, os.path.join(TOOLS, "theme"))
sys.path.insert(0, TOOLS)
import census  # noqa: E402  norm, pattern_re


def find_tool(name):
    """ez2play / ez2bga / ez2asset. EZ2_EDITOR_TOOLS names the build to use -
    CTest builds its own tree (check.sh uses build-check/), and picking
    whatever `build/` holds would test a stale binary."""
    dirs = [os.environ["EZ2_EDITOR_TOOLS"]] if os.environ.get("EZ2_EDITOR_TOOLS") else []
    for d in dirs + ["build", "build-check", "."]:
        p = d if os.path.isabs(d) else os.path.join(PORT_DIR, d)
        p = os.path.join(p, name)
        if os.path.exists(p) or os.path.exists(p + ".exe"):
            return p
    return name


def resolve_ci(root, rel):
    """The game's path walked case-insensitively, one component at a time."""
    cur = root
    for comp in [c for c in rel.replace("\\", "/").split("/") if c and c != "."]:
        try:
            names = os.listdir(cur)
        except OSError:
            return None
        hit = comp if comp in names else next((n for n in names if n.lower() == comp.lower()), None)
        if hit is None:
            return None
        cur = os.path.join(cur, hit)
    return cur


def texture_file(root, rel):
    """A texture's file in a tree: the name as asked, else the .bmp/.abm twin."""
    p = resolve_ci(root, rel)
    if p:
        return p
    base, ext = os.path.splitext(rel)
    for alt in {".bmp": (".abm",), ".abm": (".bmp",)}.get(ext.lower(), ()):
        p = resolve_ci(root, base + alt)
        if p:
            return p
    return None


def norm(rel):
    return census.norm(rel)


def game_rel(path, bases):
    """A draw record's texture name (a game path, or a file under the game
    root, a theme or the HD pack) as a norm()ed game path."""
    p = path.replace("\\", "/")
    if p.startswith("/") or re.match(r"^[A-Za-z]:/", p):
        for b in bases:
            if not b:
                continue
            bb = os.path.abspath(b).replace("\\", "/").rstrip("/") + "/"
            if p.lower().startswith(bb.lower()):
                p = p[len(bb):]
                break
        else:
            return norm(p)
    r = norm(p)
    if r.endswith(".dds"):
        r = r[:-4] + ".abm"
    return r


def matcher(pattern):
    """A role path or pattern as a predicate over norm() game paths."""
    p = norm(pattern)
    if "%" in p:
        rx = census.pattern_re(p)
        return rx.match
    return lambda n: n == p


STATIC = os.path.join(HERE, "static")
_static_cache = {}


def page(name):
    """A page from tools/editor/static (EDITOR-ROADMAP.md O6). The pages
    used to be JavaScript inside Python strings - no linter, no
    highlighting, and clipedit.py at 1,331 lines. They are plain files now,
    re-read when they change on disk, so editing one is a browser reload
    and still no build step, no bundler, no dependency."""
    path = os.path.join(STATIC, name)
    try:
        st = os.stat(path)
    except OSError:
        return None
    key = (st.st_mtime_ns, st.st_size)
    hit = _static_cache.get(name)
    if hit and hit[0] == key:
        return hit[1]
    with open(path, "rb") as f:
        data = f.read()
    _static_cache[name] = (key, data)
    return data


def send_page(h, name, ctype=None):
    """Serve a static page, revalidated by mtime (so a reload picks an edit
    up, and an unchanged page costs a 304)."""
    data = page(name)
    if data is None:
        h.send(404, "no page %s" % name)
        return
    tag = '"%s-%d"' % (name, len(data))
    if h.headers.get("If-None-Match") == tag:
        h.send_response(304)
        h.send_header("ETag", tag)
        h.send_header("Cache-Control", "no-cache")
        h.end_headers()
        return
    if ctype is None:
        ctype = ("application/javascript; charset=utf-8" if name.endswith(".js")
                 else "text/css; charset=utf-8" if name.endswith(".css")
                 else "text/html; charset=utf-8")
    h.send(200, data, ctype, gz=True,
           headers=[("ETag", tag), ("Cache-Control", "no-cache")])


def query(url):
    return {k: v[0] for k, v in urllib.parse.parse_qs(urllib.parse.urlparse(url).query).items()}


def send_json(h, obj, code=200):
    h.send(code, json.dumps(obj), "application/json")


def read_upload(h, default_name=""):
    """What a drop posted, as [(name, bytes)]: a multipart/form-data body -
    several files, or a folder the page walked - or the raw body as one file
    named by `?name=`. The pages send multipart only when there is more
    than one file."""
    n = int(h.headers.get("Content-Length", "0") or 0)
    body = h.rfile.read(n) if n else b""
    ctype = h.headers.get("Content-Type", "") or ""
    if not ctype.lower().startswith("multipart/form-data"):
        return [(default_name or "drop", body)]
    from email.parser import BytesParser
    from email.policy import HTTP
    msg = BytesParser(policy=HTTP).parsebytes(
        b"Content-Type: " + ctype.encode() + b"\r\nMIME-Version: 1.0\r\n\r\n" + body)
    out = []
    for part in msg.iter_parts() if msg.is_multipart() else []:
        name = part.get_filename() or part.get_param("name", header="content-disposition") or "drop"
        payload = part.get_payload(decode=True)
        if payload is not None:
            out.append((os.path.basename(str(name)), payload))
    return out or [(default_name or "drop", b"")]


# ---- ini files, edited in place ---------------------------------------------

def read_ini(path):
    """[(section, {key: value})] in file order; `;` comments dropped. A
    repeated section merges into the first."""
    try:
        with open(path, encoding="utf-8-sig", errors="replace") as f:
            return read_ini_text(f.read())
    except OSError:
        return []


def read_ini_text(text):
    out, index, cur = [], {}, None
    for line in text.lstrip("\ufeff").splitlines():
        s = line.split(";", 1)[0].strip()
        if not s:
            continue
        if s.startswith("[") and "]" in s:
            name = s[1:s.index("]")].strip()
            if name not in index:
                index[name] = {}
                out.append((name, index[name]))
            cur = index[name]
        elif "=" in s and cur is not None:
            k, v = s.split("=", 1)
            cur[k.strip()] = v.strip()
    return out


def ini_merge(path, updates, header=None):
    """Set keys in an ini file, keeping every other line and comment as it is.
    `updates` is {section: {key: value}}; a value of None removes the key, a
    section mapped to None removes the whole section. New sections are
    appended. The file is created (with `header` lines) when missing."""
    try:
        with open(path, encoding="utf-8-sig", errors="replace") as f:
            lines = f.read().splitlines()
    except OSError:
        lines = list(header or [])
    pending = {s: dict(kv) if kv is not None else None for s, kv in updates.items()}
    out, sec, drop = [], None, False

    def flush(section):
        kv = pending.get(section)
        if kv:
            for k, v in kv.items():
                if v is not None:
                    out.append("%s = %s" % (k, v))
            pending[section] = {}

    for line in lines:
        s = line.split(";", 1)[0].strip()
        if s.startswith("[") and "]" in s:
            # before the next header: what the previous section still owes,
            # placed after its last key rather than after trailing blanks
            if sec is not None and not drop:
                tail = []
                while out and not out[-1].strip():
                    tail.append(out.pop())
                flush(sec)
                out.extend(reversed(tail))
            sec = s[1:s.index("]")].strip()
            drop = sec in pending and pending[sec] is None
            if not drop:
                out.append(line)
            continue
        if drop:
            continue
        if sec in pending and pending[sec] and "=" in s:
            k = s.split("=", 1)[0].strip()
            if k in pending[sec]:
                v = pending[sec].pop(k)
                if v is not None:
                    comment = line[line.index(";"):] if ";" in line else ""
                    out.append(("%s = %s" % (k, v)) + (("    " + comment) if comment else ""))
                continue
        out.append(line)
    if sec is not None and not drop:
        flush(sec)
    for section, kv in pending.items():
        if kv:
            vals = [(k, v) for k, v in kv.items() if v is not None]
            if vals:
                if out and out[-1].strip():
                    out.append("")
                out.append("[%s]" % section)
                out.extend("%s = %s" % kv2 for kv2 in vals)
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")
    os.replace(tmp, path)


# ---- the port's tools ----------------------------------------------------------

def asset_info(asset, path):
    """(w, h, bpp) of a texture file, or None."""
    r = subprocess.run([asset, "info", path], capture_output=True, text=True)
    m = re.search(r"\s(\d+)x(\d+)\s+(\d+)bpp", r.stdout)
    return (int(m.group(1)), int(m.group(2)), int(m.group(3))) if m else None


def headless_env():
    return dict(os.environ, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy")


def run(cmd, timeout, env=None):
    """subprocess.run that also ends an ez2play which ignores SIGTERM:
    (returncode or None on timeout, stdout)."""
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                         env=env, errors="replace")
    try:
        out, _ = p.communicate(timeout=timeout)
        return p.returncode, out
    except subprocess.TimeoutExpired:
        p.terminate()
        try:
            out, _ = p.communicate(timeout=3)
        except subprocess.TimeoutExpired:
            p.kill()
            out, _ = p.communicate()
        return None, out


def game_exe(state):
    return state.exe or os.path.join(state.root, "EZ2AC_Unpacked.exe")
