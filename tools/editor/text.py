"""Text plates (EDITOR-ROADMAP.md step 4): a plate's FONT, STYLE and
PLACEMENT, never its words (MODDING.md decision 8).

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

The plates are the port's native-text manifests (text/manifest*.ini,
TEXT.md section 3); a theme's `text/manifest.ini` restyles their lines by
key (ez2_textspec_overlay). The preview is `ez2asset plate`, the loader's
own renderer, with the edited lines as a scratch overlay.

    GET  /text                      the page (?path=GAME opens that plate)
    GET  /text/plates               [{path, keys, words}] every plate
    GET  /text/plate?path=GAME      its default lines and the theme's
    POST /text/preview?path=GAME&scale=N   body {lines} -> PNG (the theme's
                                    saved styles when there is no body)
    GET  /text/original?path=GAME&scale=N  the port's own rendering
    POST /text/save?path=GAME       body {lines} -> the theme's text/manifest.ini
    POST /text/reset?path=GAME      the theme's section removed
"""
import os
import subprocess

from . import common, textures

TEXT_DIR = os.path.join(common.PORT_DIR, "text")
MANIFESTS = ("manifest.ini", "manifest.songs.ini", "manifest.lift.ini")
FACES = ("bold", "light", "cjk", "cjkbold")
ALIGNS = ("left", "center", "right")


def parse_line(val):
    parts = [p.strip() for p in val.split("|")]
    if len(parts) < 5:
        return None
    try:
        x, base, cap = [float(v) for v in parts[1].split(",")]
    except ValueError:
        return None
    face, _, style = parts[2].partition("+")
    colour, _, halo = parts[3].partition("/")
    lit = parts[0][1:parts[0].rfind('"')] if parts[0].startswith('"') else None
    return {"key": None if lit is not None else parts[0], "lit": lit,
            "x": x, "baseline": base, "cap": cap, "face": face.strip(),
            "oblique": style.strip() == "oblique", "colour": colour.strip().lower(),
            "halo": halo.strip().lower() or None, "align": parts[4].lower(),
            "max_width": int(float(parts[5])) if len(parts) > 5 and parts[5] else 0}


def format_line(l):
    word = '"%s"' % l["lit"] if l.get("lit") is not None else l["key"]
    face = l["face"] + ("+oblique" if l.get("oblique") else "")
    col = l["colour"] + ("/" + l["halo"] if l.get("halo") else "")
    g = lambda v: ("%g" % float(v))  # noqa: E731
    return "%s | %s,%s,%s | %s | %s | %s | %d" % (word, g(l["x"]), g(l["baseline"]), g(l["cap"]),
                                                   face, col, l["align"], int(l.get("max_width") or 0))


def read_manifest(path):
    """{norm path: {"section", "size", "mask", "base", "lines": [...]}} - lines kept in order."""
    out, cur = {}, None
    try:
        text = open(path, encoding="utf-8-sig", errors="replace").read()
    except OSError:
        return out
    for raw in text.splitlines():
        s = strip_comment(raw).strip()
        if not s:
            continue
        if s.startswith("[") and "]" in s:
            name = s[1:s.index("]")].strip()
            cur = None if name == "fonts" else out.setdefault(common.norm(name), {
                "section": name, "size": None, "mask": None, "base": None, "lines": []})
            continue
        if cur is None or "=" not in s:
            continue
        k, v = [t.strip() for t in s.split("=", 1)]
        if k == "line":
            l = parse_line(v)
            if l:
                cur["lines"].append(l)
        elif k in ("size", "mask", "base"):
            cur[k] = v
    return out


def strip_comment(s):
    quoted = False
    for i, ch in enumerate(s):
        if ch == '"':
            quoted = not quoted
        elif ch == ";" and not quoted:
            return s[:i]
    return s


def strings(lang=None):
    words = {}
    for leaf in ["strings.ini"] + (["strings.%s.ini" % lang] if lang else []):
        try:
            for line in open(os.path.join(TEXT_DIR, leaf), encoding="utf-8-sig", errors="replace"):
                if "=" in line and not line.lstrip().startswith((";", "[", "@")):
                    k, v = line.split("=", 1)
                    words[k.strip()] = v.strip()
        except OSError:
            pass
    return words


class Plates:
    def __init__(self, state):
        self.state = state
        self._default = None

    def default(self):
        if self._default is None:
            d = {}
            for m in MANIFESTS:
                for k, v in read_manifest(os.path.join(TEXT_DIR, m)).items():
                    d.setdefault(k, v)
            self._default = d
        return self._default

    def theme_file(self):
        return os.path.join(self.state.theme, "text", "manifest.ini")

    def theme(self):
        return read_manifest(self.theme_file())

    def plate(self, path):
        n = common.norm(path)
        d = self.default().get(n)
        if not d:
            return None
        t = self.theme().get(n)
        # the effective lines: each default line restyled by the theme's line
        # of the same key (first unmatched), as ez2_textspec_overlay does
        eff, used = [], set()
        for l in d["lines"]:
            hit = None
            for i, tl in enumerate(t["lines"] if t else []):
                if i in used:
                    continue
                if (tl["lit"] is not None and tl["lit"] == l["lit"]) or (tl["lit"] is None and tl["key"] == l["key"]):
                    hit = i
                    break
            if hit is not None:
                used.add(hit)
                e = dict(t["lines"][hit])
                e["themed"] = True
            else:
                e = dict(l)
                e["themed"] = False
            eff.append(e)
        words = strings(self.lang())
        return {"path": d["section"], "size": d["size"], "mask": d["mask"], "base": d["base"],
                "default": d["lines"], "lines": eff, "theme_has": bool(t),
                "words": {l["key"]: words.get(l["key"], "") for l in d["lines"] if l["key"]}}

    def lang(self):
        from . import themes
        p = os.path.join(os.path.dirname(themes.themes_dir(self.state)), "settings.ini")
        try:
            for line in open(p, encoding="utf-8", errors="replace"):
                k, _, v = line.partition("=")
                if k.strip() == "Language":
                    return v.split(";")[0].strip() or None
        except OSError:
            pass
        return None

    def clean_lines(self, path, lines):
        """Only restyles of the plate's own words, in the default's order."""
        d = self.default().get(common.norm(path))
        if not d:
            return None, "%s has no plate" % path
        out = []
        for l in lines:
            match = [x for x in d["lines"] if (l.get("lit") is not None and x["lit"] == l.get("lit"))
                     or (l.get("lit") is None and x["key"] == l.get("key"))]
            if not match:
                return None, "%s is not one of this plate's words" % (l.get("key") or l.get("lit"))
            if l.get("face") not in FACES:
                return None, "face %r: the loader knows %s" % (l.get("face"), ", ".join(FACES))
            if l.get("align") not in ALIGNS:
                return None, "align %r" % l.get("align")
            for c in (l.get("colour"), l.get("halo")):
                if c and (len(c) != 6 or any(ch not in "0123456789abcdef" for ch in c.lower())):
                    return None, "colour %r is not rrggbb" % c
            try:
                float(l["x"]), float(l["baseline"]), float(l["cap"])
            except (KeyError, TypeError, ValueError):
                return None, "x, baseline and cap are numbers"
            out.append(l)
        return out, ""

    def write_section(self, target, section, lines):
        """Replace (or with lines=None remove) one section of a theme text
        manifest, keeping the rest of the file."""
        try:
            text = open(target, encoding="utf-8-sig", errors="replace").read().splitlines()
        except OSError:
            text = ["; a theme's text styles (TEXT.md section 3): font, style and placement",
                    "; of the port's plates, by key - never words (MODDING.md decision 8)"]
        out, skip, want = [], False, common.norm(section)
        for raw in text:
            s = strip_comment(raw).strip()
            if s.startswith("[") and "]" in s:
                skip = common.norm(s[1:s.index("]")].strip()) == want
                if skip:
                    continue
            if not skip:
                out.append(raw)
        while out and not out[-1].strip():
            out.pop()
        if lines:
            out += ["", "[%s]" % section] + ["line = " + format_line(l) for l in lines]
        if not [l for l in out if strip_comment(l).strip().startswith("[")]:
            if os.path.exists(target):
                os.unlink(target)
            return
        os.makedirs(os.path.dirname(target), exist_ok=True)
        with open(target + ".tmp", "w", encoding="utf-8") as f:
            f.write("\n".join(out) + "\n")
        os.replace(target + ".tmp", target)

    def render(self, path, scale, overlay=None):
        st = self.state
        out = os.path.join(st.scratch, "plate-%d.png" % os.getpid())
        cmd = [st.asset, "plate", TEXT_DIR, path, out, "--scale", str(scale)]
        lang = self.lang()
        if lang:
            cmd += ["--lang", lang]
        if overlay:
            cmd += ["--theme-text", overlay]
        d = self.default().get(common.norm(path))
        if d and d.get("base"):
            g = common.texture_file(st.theme, path) or common.texture_file(st.root, path)
            if g:
                cmd += ["--base", g]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0 or not os.path.exists(out):
            return None, (r.stderr or r.stdout).strip()
        with open(out, "rb") as f:
            data = f.read()
        os.unlink(out)
        return data, ""

    def preview(self, path, scale, lines):
        if lines is None:
            tf = self.theme_file()
            return self.render(path, scale, tf if os.path.exists(tf) else None)
        lines, err = self.clean_lines(path, lines)
        if err:
            return None, err
        tmp = os.path.join(self.state.scratch, "plate-overlay.ini")
        if os.path.exists(tmp):
            os.unlink(tmp)
        self.write_section(tmp, self.default()[common.norm(path)]["section"], lines)
        return self.render(path, scale, tmp)

    def save(self, path, lines):
        d = self.default().get(common.norm(path))
        if not d:
            return "%s has no plate" % path
        lines, err = self.clean_lines(path, lines)
        if err:
            return err
        # only the lines that differ from the port's own
        keep = []
        for l in lines:
            base = next((x for x in d["lines"] if x["key"] == l.get("key") and x["lit"] == l.get("lit")), None)
            if base is None or format_line(base) != format_line(l):
                keep.append(l)
        self.write_section(self.theme_file(), d["section"], keep)
        return ""


def _plates(state):
    if getattr(state, "plates", None) is None:
        state.plates = Plates(state)
    return state.plates


def handle(h, state, method, u):
    p = u.path
    if not (p == "/text" or p.startswith("/text/")):
        return False
    pl = _plates(state)
    q = common.query(h.path)
    path = q.get("path", "")
    scale = max(1, min(6, int(q.get("scale", "3") or 3)))
    if method == "GET" and p == "/text":
        common.send_page(h, "text.html")
    elif method == "GET" and p == "/text/plates":
        words = strings(pl.lang())
        themed = set(pl.theme())
        rows = []
        for n, d in sorted(pl.default().items()):
            keys = [l["key"] or ('"%s"' % l["lit"]) for l in d["lines"]]
            rows.append({"path": d["section"], "norm": n, "themed": n in themed, "base": bool(d["base"]),
                         "words": " / ".join(words.get(l["key"], "") if l["key"] else l["lit"] for l in d["lines"])[:80],
                         "keys": keys})
        common.send_json(h, rows)
    elif method == "GET" and p == "/text/plate":
        r = pl.plate(path)
        if r is None:
            h.send(404, "%s has no plate" % path)
        else:
            r["faces"] = FACES
            r["aligns"] = ALIGNS
            common.send_json(h, r)
    elif p in ("/text/preview", "/text/original"):
        if p == "/text/original":
            data, err = pl.render(path, scale)
        else:
            body = h.body_json() if method == "POST" else None
            data, err = pl.preview(path, scale, body.get("lines") if body else None)
        if data is None:
            h.send(400, err)
        else:
            h.send(200, data, "image/png")
    elif method == "POST" and p == "/text/save":
        err = pl.save(path, (h.body_json() or {}).get("lines", []))
        if err:
            h.send(400, err)
        else:
            textures.invalidate(state, [path])
            common.send_json(h, pl.plate(path))
    elif method == "POST" and p == "/text/reset":
        d = pl.default().get(common.norm(path))
        if d:
            pl.write_section(pl.theme_file(), d["section"], None)
        common.send_json(h, pl.plate(path) or {})
    else:
        h.send(404, "not here")
    return True


